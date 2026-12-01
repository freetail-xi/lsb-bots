//
// An orb pilots one named bot. think fights, pulls, walks, and recovers every tick.
// The model is asked at a decision point: a goal ends, the bag fills, the time limit hits,
// the bot dies, the party or an invite changes, or a player talks to it. While idle it is
// asked at most once per ORB_PILOT_SECONDS. A decision is a lease and is not polled.
// HTTP stays off the tick thread.
//
//   ORB_PILOT false, or a bot whose name is not in ORB_PILOTS: nothing here runs.
//

#include "bots.h"
#include "bot_route.h"

#include "common/logging.h"
#include "common/settings.h"

#include "map/ai/ai_container.h"
#include "map/alliance.h"
#include "map/entities/char_entity.h"
#include "map/enums/chat_message_type.h"
#include "map/enums/party_kind.h"
#include "map/items/item.h"
#include "map/party.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace bots
{

namespace
{

constexpr std::size_t kStateCap = 1000;
constexpr std::size_t kSayCap   = 110;
constexpr int         kLineCap  = 80;

constexpr std::array<const char*, 23> kJobs = {
    "",    "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
    "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
};

// kLeaseMinutes below is the "90" in this prompt. One "{}" only: it becomes the bot's name.
constexpr std::string_view kSystem =
    "You're {}, choosing your own next action in Final Fantasy XI. Call exactly one tool.\n"
    "The state message is the event that woke you. reason is one short line, under 80 characters.\n"
    "You are asked when a goal ends, the bag is full, the time limit hits, you die, the party or an invite changes, a player talks to you, or you are idle.\n"
    "Fighting, pulling, weapon skills, healing, and walking are already handled. A lasting tool is a lease: it runs until its stop or its minutes, and you are not asked while it runs.\n"
    "minutes is that limit, 5 to 240. Omit it for 90. hunt_camp's until is the level to stop at.\n"
    "If the state shows a Lease, it is still running. keep_going keeps it.\n"
    "Real players come first: do not take their camp, their claim, their loot, or an alliance spot they need.\n"
    "Do not leave a party that has a real player. Do not trade gil or items, and do not grant yourself anything.\n"
    "fish, craft and gather are solo only: they are refused in a party. Accepting an invite means you level with that party, and a party you just joined is not left for 20 minutes.\n"
    "craft needs a craft skill and its materials in your bag; a new character usually has neither, so level with hunt_camp first.\n"
    "travel uses the same walk you already use. If you cannot do a thing, call keep_going.\n"
    "A tool you were refused is named at the end of the state. Pick something else.\n";

// The only tools the model may call. reason is required on every one.
constexpr std::string_view kTools = R"([{"type":"function","function":{"name":"hunt_camp","description":"Camp and fight until the until level or the time limit. Pulls and weapon skills stay with the bot. until is the level to stop at. minutes defaults to 90.","parameters":{"type":"object","properties":{"level":{"type":"integer"},"until":{"type":"integer"},"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"follow","description":"Follow this party or alliance member until the time limit. minutes defaults to 90.","parameters":{"type":"object","properties":{"name":{"type":"string"},"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["name","reason"]}}},{"type":"function","function":{"name":"stay","description":"Stay put until the time limit. Fight, but do not follow. minutes defaults to 90.","parameters":{"type":"object","properties":{"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"party_invite","description":"Invite this person into the party.","parameters":{"type":"object","properties":{"name":{"type":"string"},"reason":{"type":"string"}},"required":["name","reason"]}}},{"type":"function","function":{"name":"party_accept","description":"Accept the pending party invite.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"party_decline","description":"Decline the pending party invite.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"party_leave","description":"Leave this bot-only party.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"alliance_accept","description":"Accept the pending alliance invite. ALLIANCE must be on.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"alliance_decline","description":"Decline the pending alliance invite.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"say","description":"Say this in /say.","parameters":{"type":"object","properties":{"text":{"type":"string"},"reason":{"type":"string"}},"required":["text","reason"]}}},{"type":"function","function":{"name":"tell","description":"Send this as a tell.","parameters":{"type":"object","properties":{"name":{"type":"string"},"text":{"type":"string"},"reason":{"type":"string"}},"required":["name","text","reason"]}}},{"type":"function","function":{"name":"party_chat","description":"Say this in party chat.","parameters":{"type":"object","properties":{"text":{"type":"string"},"reason":{"type":"string"}},"required":["text","reason"]}}},{"type":"function","function":{"name":"linkshell_chat","description":"Say this in linkshell chat.","parameters":{"type":"object","properties":{"text":{"type":"string"},"reason":{"type":"string"}},"required":["text","reason"]}}},{"type":"function","function":{"name":"fish","description":"Fish until the trip ends, the bag fills, or the time limit. minutes defaults to 90.","parameters":{"type":"object","properties":{"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"craft","description":"Craft until the trip ends, the bag fills, or the time limit. skill is the craft name, or omit it. minutes defaults to 90.","parameters":{"type":"object","properties":{"skill":{"type":"string"},"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"gather","description":"Gather until the trip ends, the bag fills, or the time limit. minutes defaults to 90.","parameters":{"type":"object","properties":{"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"travel","description":"Travel to this zone or city by the existing walk. Ends on arrival or the time limit. minutes defaults to 90.","parameters":{"type":"object","properties":{"where":{"type":"string"},"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["where","reason"]}}},{"type":"function","function":{"name":"rest","description":"Rest until healthy or the time limit. minutes defaults to 90.","parameters":{"type":"object","properties":{"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"log_out","description":"Log out the way a session already ends, once free.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"keep_going","description":"Let the current behaviour keep running until the time limit. minutes defaults to 90.","parameters":{"type":"object","properties":{"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["reason"]}}}])";

struct JsonMember;

struct Json
{
    using Array  = std::vector<Json>;
    using Object = std::vector<JsonMember>;

    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> value;

    auto get(const std::string& key) const -> const Json*;
    auto at(const std::size_t index) const -> const Json*;
    auto str() const -> std::string;
    auto num() const -> double;
};

struct JsonMember
{
    std::string name;
    Json        value;
};

auto Json::get(const std::string& key) const -> const Json*
{
    if (const auto* object = std::get_if<Object>(&value))
    {
        for (const auto& member : *object)
        {
            if (member.name == key)
            {
                return &member.value;
            }
        }
    }
    return nullptr;
}

auto Json::at(const std::size_t index) const -> const Json*
{
    const auto* array = std::get_if<Array>(&value);
    return array != nullptr && index < array->size() ? &(*array)[index] : nullptr;
}

auto Json::str() const -> std::string
{
    if (const auto* text = std::get_if<std::string>(&value))
    {
        return *text;
    }
    return {};
}

auto Json::num() const -> double
{
    if (const auto* number = std::get_if<double>(&value))
    {
        return *number;
    }
    return 0.0;
}

class JsonReader
{
public:
    explicit JsonReader(const std::string& text)
    : text_(text)
    {
    }

    auto read() -> std::optional<Json>
    {
        auto value = parse(0);
        skipSpace();
        return value && at_ == text_.size() ? value : std::nullopt;
    }

private:
    static constexpr int kMaxDepth = 32;

    void skipSpace()
    {
        while (at_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[at_])))
        {
            ++at_;
        }
    }

    auto parseString() -> std::optional<std::string>
    {
        if (at_ >= text_.size() || text_[at_] != '"')
        {
            return std::nullopt;
        }
        std::string out;
        for (++at_; at_ < text_.size(); ++at_)
        {
            const char c = text_[at_];
            if (c == '"')
            {
                ++at_;
                return out;
            }
            if (c != '\\')
            {
                out += c;
                continue;
            }
            if (++at_ >= text_.size())
            {
                return std::nullopt;
            }
            switch (text_[at_])
            {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'u':
                    if (at_ + 4 >= text_.size())
                    {
                        return std::nullopt;
                    }
                    at_ += 4;
                    out += '?';
                    break;
                default: out += text_[at_]; break;
            }
        }
        return std::nullopt;
    }

    auto parse(const int depth) -> std::optional<Json>
    {
        skipSpace();
        if (at_ >= text_.size() || depth > kMaxDepth)
        {
            return std::nullopt;
        }
        const char c = text_[at_];
        if (c == '"')
        {
            auto text = parseString();
            return text ? std::optional<Json>(Json{ std::move(*text) }) : std::nullopt;
        }
        if (c == '{')
        {
            ++at_;
            Json::Object object;
            skipSpace();
            if (at_ < text_.size() && text_[at_] == '}')
            {
                ++at_;
                return Json{ std::move(object) };
            }
            while (at_ < text_.size())
            {
                auto name = parseString();
                skipSpace();
                if (!name || at_ >= text_.size() || text_[at_] != ':')
                {
                    return std::nullopt;
                }
                ++at_;
                auto value = parse(depth + 1);
                if (!value)
                {
                    return std::nullopt;
                }
                object.push_back(JsonMember{ std::move(*name), std::move(*value) });
                skipSpace();
                if (at_ < text_.size() && text_[at_] == ',')
                {
                    ++at_;
                    continue;
                }
                if (at_ < text_.size() && text_[at_] == '}')
                {
                    ++at_;
                    return Json{ std::move(object) };
                }
                return std::nullopt;
            }
            return std::nullopt;
        }
        if (c == '[')
        {
            ++at_;
            Json::Array array;
            skipSpace();
            if (at_ < text_.size() && text_[at_] == ']')
            {
                ++at_;
                return Json{ std::move(array) };
            }
            while (at_ < text_.size())
            {
                auto value = parse(depth + 1);
                if (!value)
                {
                    return std::nullopt;
                }
                array.push_back(std::move(*value));
                skipSpace();
                if (at_ < text_.size() && text_[at_] == ',')
                {
                    ++at_;
                    continue;
                }
                if (at_ < text_.size() && text_[at_] == ']')
                {
                    ++at_;
                    return Json{ std::move(array) };
                }
                return std::nullopt;
            }
            return std::nullopt;
        }
        if (text_.compare(at_, 4, "true") == 0)
        {
            at_ += 4;
            return Json{ true };
        }
        if (text_.compare(at_, 5, "false") == 0)
        {
            at_ += 5;
            return Json{ false };
        }
        if (text_.compare(at_, 4, "null") == 0)
        {
            at_ += 4;
            return Json{ nullptr };
        }
        const auto start = at_;
        if (c == '-')
        {
            ++at_;
        }
        auto sawDigit = false;
        while (at_ < text_.size() && (std::isdigit(static_cast<unsigned char>(text_[at_])) || text_[at_] == '.'))
        {
            if (std::isdigit(static_cast<unsigned char>(text_[at_])))
            {
                sawDigit = true;
            }
            ++at_;
        }
        // 1.2e-3 and 1e+2. A bare 'e' is not an exponent, so the next token stays put.
        if (sawDigit && at_ < text_.size() && (text_[at_] == 'e' || text_[at_] == 'E'))
        {
            const auto exp = at_;
            ++at_;
            if (at_ < text_.size() && (text_[at_] == '+' || text_[at_] == '-'))
            {
                ++at_;
            }
            const auto expDigits = at_;
            while (at_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[at_])))
            {
                ++at_;
            }
            if (at_ == expDigits)
            {
                at_ = exp;
            }
        }
        if (at_ == start || (at_ == start + 1 && text_[start] == '-'))
        {
            return std::nullopt;
        }
        const auto slice = text_.substr(start, at_ - start);
        char*      end   = nullptr;
        const auto number = std::strtod(slice.c_str(), &end);
        if (end == slice.c_str())
        {
            return std::nullopt;
        }
        return Json{ number };
    }

    const std::string& text_;
    std::size_t        at_{};
};

auto lower(std::string text) -> std::string
{
    for (auto& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

auto squash(std::string text) -> std::string
{
    std::string out;
    for (const unsigned char c : text)
    {
        if (std::isalnum(c))
        {
            out += static_cast<char>(std::tolower(c));
        }
    }
    return out;
}

auto escape(const std::string& text) -> std::string
{
    std::string out;
    out.reserve(text.size());
    for (const unsigned char c : text)
    {
        switch (c)
        {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            default:
                out += c < 0x20 ? ' ' : static_cast<char>(c);
                break;
        }
    }
    return out;
}

auto clip(std::string text, const std::size_t cap) -> std::string
{
    if (text.size() > cap)
    {
        // Cut before the lead byte of a split character: a dangling lead is invalid UTF-8 and the JP path drops the line.
        auto end = cap;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
        {
            --end;
        }
        text.resize(end);
    }
    return text;
}

auto oneLine(std::string text) -> std::string
{
    for (auto& c : text)
    {
        if (c == '\n' || c == '\r' || c == '\t')
        {
            c = ' ';
        }
    }
    return clip(std::move(text), 80);
}

void showLine(std::string line)
{
    line = clip(std::move(line), 160);
    ShowInfoFmt("{}", line);
}

auto jobAbbrev(const xi::Job job) -> const char*
{
    const auto index = static_cast<std::size_t>(job);
    return index < kJobs.size() && kJobs[index][0] != '\0' ? kJobs[index] : "?";
}

struct NameList
{
    std::string              raw;
    std::vector<std::string> written; // as set, trimmed
    std::vector<std::string> folded;
};

auto pilotList() -> const NameList&
{
    static NameList cached;
    const auto      raw = orbPilotNames();
    if (raw == cached.raw)
    {
        return cached;
    }
    cached.raw = raw;
    cached.written.clear();
    cached.folded.clear();
    std::string token;
    const auto  push = [&]()
    {
        const auto start = token.find_first_not_of(" \t");
        const auto end   = token.find_last_not_of(" \t");
        if (start != std::string::npos)
        {
            auto name = token.substr(start, end - start + 1);
            cached.folded.push_back(lower(name));
            cached.written.push_back(std::move(name));
        }
        token.clear();
    };
    for (const char c : raw)
    {
        if (c == ',')
        {
            push();
        }
        else
        {
            token += c;
        }
    }
    push();
    return cached;
}

auto isPilot(const std::string& name) -> bool
{
    if (!orbPilotOn())
    {
        return false;
    }
    const auto folded = lower(name);
    const auto& list  = pilotList();
    return std::ranges::find(list.folded, folded) != list.folded.end();
}

enum class Claim : uint8
{
    None,
    AcceptParty,
    DeclineParty,
    AcceptAlliance,
    DeclineAlliance,
};

struct Decision
{
    std::string tool;
    std::string args; // the parenthetical in the log
    std::string reason;
    bool        illegal{};
    bool        ok{};
    int         status{};
    int         tokens{};
    uint32      epoch{}; // the login this ask belonged to
};

// A lasting decision. think carries it out until a stop, and the model is not asked.
constexpr int kLeaseMinutes = 90;
constexpr int kLeaseCap     = 240;
constexpr int kLeaseFloor   = 5; // a shorter lease would be the minute poll again

enum class LeaseKind : uint8
{
    None = 0,
    Hunt,
    Travel,
    Follow,
    Stay,
    Rest,
    Fish,
    Craft,
    Gather,
    Keep,
};

struct Lease
{
    LeaseKind         kind{ LeaseKind::None };
    timer::time_point until{};
    uint8             untilLevel{}; // hunt stops at this main level; 0 means time only
    uint16            zone{};       // travel destination
    uint8             campLevel{};  // the hunt_camp level argument, 0 means the bot's own
    bool              sawTrip{};    // the walk or the trip was seen, so its end is the goal
    std::string       label;
};

constexpr auto kStayJoined = std::chrono::minutes(20);

struct Pilot
{
    bool              seen{};
    uint32            lastParty{};
    bool              allied{};
    bool              dead{};
    bool              bagFull{};
    uint32            inviteFrom{};
    bool              event{};
    bool              skipParty{}; // the invite chain changed the party; not a new event
    std::string       askWhy;      // the event line, empty when the next ask is idle
    std::string       refused; // "fish (no rod)", shown on the next ask
    Lease             lease{};
    timer::time_point reaimAt{};
    timer::time_point lastSent{};
    bool              failed{};
    bool              inFlight{};
    std::deque<timer::time_point> sent;
    bool              capLogged{};
    timer::time_point yieldUntil{};
    bool              holding{};
    timer::time_point heldAt{};
    float             heldX{};
    float             heldZ{};
    uint16            heldZone{};
    uint8             heldActivity{};
    bool              heldFish{};
    bool              heldCraft{};
    bool              heldGather{};
    bool              heldHead{};
    bool              setStay{};
    bool              setFollow{};
    bool              setRest{};
    Claim             claim{ Claim::None };
    uint32            claimFrom{}; // InvitePending.entity.UniqueNo this claim was for
    timer::time_point joinedAt{}; // the last party_accept; party_leave waits kStayJoined after it
    std::deque<std::string> lines;
};

std::map<uint32, Pilot>& pilots()
{
    static auto& held = *new std::map<uint32, Pilot>;
    return held;
}

auto pilotOf(const uint32 charId) -> Pilot&
{
    return pilots()[charId];
}

// Bumped on logout so a result from the previous login cannot be applied.
std::map<uint32, uint32>& pilotEpochs()
{
    static auto& held = *new std::map<uint32, uint32>;
    return held;
}

auto pilotEpoch(const uint32 charId) -> uint32
{
    const auto it = pilotEpochs().find(charId);
    return it == pilotEpochs().end() ? 0 : it->second;
}

// Pool names, folded, so a tell from another map is still a bot or a real player.
std::set<std::string> poolFolded;

void rememberPoolNames(const std::vector<PoolEntry>& pool)
{
    poolFolded.clear();
    for (const auto& entry : pool)
    {
        poolFolded.insert(lower(entry.name));
    }
}

auto isPoolName(const std::string& name) -> bool
{
    return poolFolded.contains(lower(name));
}

struct Job
{
    uint32      charId{};
    uint32      epoch{};
    std::string body;
};

struct Shared
{
    std::mutex              mutex;
    std::condition_variable wake;
    std::deque<Job>         jobs;
    std::vector<Decision>   results;
    std::vector<uint32>     resultIds;
};

Shared& shared = *new Shared;

void dropPilot(const uint32 charId)
{
    if (!pilots().contains(charId))
    {
        return;
    }
    ++pilotEpochs()[charId];
    pilots().erase(charId);
    std::lock_guard lock(shared.mutex);
    for (auto it = shared.jobs.begin(); it != shared.jobs.end();)
    {
        if (it->charId == charId)
        {
            it = shared.jobs.erase(it);
        }
        else
        {
            ++it;
        }
    }
    for (std::size_t i = 0; i < shared.resultIds.size();)
    {
        if (shared.resultIds[i] != charId)
        {
            ++i;
            continue;
        }
        shared.resultIds.erase(shared.resultIds.begin() + static_cast<std::ptrdiff_t>(i));
        shared.results.erase(shared.results.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

auto knownTool(const std::string& name) -> bool
{
    static constexpr std::array<std::string_view, 20> names = {
        "hunt_camp",      "follow",         "stay",           "party_invite",    "party_accept", "party_decline", "party_leave",
        "alliance_accept", "alliance_decline", "say",          "tell",            "party_chat",   "linkshell_chat", "fish",
        "craft",          "gather",         "travel",         "rest",            "log_out",      "keep_going",
    };
    return std::ranges::find(names, std::string_view(name)) != names.end();
}

void worker()
{
    while (true)
    {
        Job job;
        {
            std::unique_lock lock(shared.mutex);
            shared.wake.wait(lock, [] { return !shared.jobs.empty(); });
            job = std::move(shared.jobs.front());
            shared.jobs.pop_front();
        }

        Decision result;
        try
        {
            const auto timeout = std::max(5, static_cast<int>(settingOr<int32>("bots.LLM_TIMEOUT", 30)));
            const auto reply   = httpPost(settings::get<std::string>("bots.LLM_URL"), settings::get<std::string>("bots.LLM_API_KEY"), job.body, timeout);
            result.status      = reply.status;
            const auto json    = reply.status == 200 ? JsonReader(reply.body).read() : std::nullopt;
            if (json)
            {
                if (const auto* usage = json->get("usage"); usage != nullptr)
                {
                    const auto* total = usage->get("total_tokens");
                    const auto  prompt = usage->get("prompt_tokens");
                    const auto  completion = usage->get("completion_tokens");
                    const auto  count = total != nullptr ? total->num() : (prompt != nullptr ? prompt->num() : 0.0) + (completion != nullptr ? completion->num() : 0.0);
                    if (count > 0.0 && count < 100000000.0)
                    {
                        result.tokens = static_cast<int>(count);
                    }
                }
            }
            const auto* choice = json && json->get("choices") ? json->get("choices")->at(0) : nullptr;
            const auto* message = choice != nullptr ? choice->get("message") : nullptr;
            const auto* calls   = message != nullptr ? message->get("tool_calls") : nullptr;
            const auto* call    = calls != nullptr ? calls->at(0) : nullptr;
            const auto* function = call != nullptr ? call->get("function") : nullptr;
            if (function == nullptr || function->get("name") == nullptr)
            {
                result.ok = false;
            }
            else
            {
                result.ok     = true;
                result.tool   = function->get("name")->str();
                result.reason = message->get("reasoning_content") != nullptr ? oneLine(message->get("reasoning_content")->str()) : std::string{};
                if (!knownTool(result.tool))
                {
                    result.illegal = true;
                }
                else
                {
                    const auto text = function->get("arguments") != nullptr ? function->get("arguments")->str() : std::string("{}");
                    auto       args = JsonReader(text.empty() ? std::string("{}") : text).read();
                    if (!args || std::get_if<Json::Object>(&args->value) == nullptr)
                    {
                        result.ok = false;
                    }
                    else
                    {
                        if (const auto* why = args->get("reason"); why != nullptr && !why->str().empty())
                        {
                            result.reason = oneLine(why->str());
                        }
                        // The tick applies this object. Keep the raw arguments; it parses them again.
                        result.args = text.empty() ? std::string("{}") : text;
                    }
                }
            }
        }
        catch (const std::exception&)
        {
            result.ok = false;
        }
        catch (...)
        {
            result.ok = false;
        }

        result.epoch = job.epoch;
        std::lock_guard lock(shared.mutex);
        shared.resultIds.push_back(job.charId);
        shared.results.push_back(std::move(result));
    }
}

std::once_flag started;

void ensureWorker()
{
    std::call_once(started, [] { std::thread(worker).detach(); });
}

auto argText(const Json& args, const char* key) -> std::string
{
    const auto* value = args.get(key);
    return value != nullptr ? value->str() : std::string{};
}

auto argLevel(const Json& args) -> uint8
{
    const auto* value = args.get("level");
    if (value == nullptr)
    {
        return 0;
    }
    if (const auto* text = std::get_if<std::string>(&value->value))
    {
        int level = 0;
        const auto [ptr, ec] = std::from_chars(text->data(), text->data() + text->size(), level);
        if (ec != std::errc{} || level <= 0 || level > static_cast<int>(levelCap()))
        {
            return 0;
        }
        return static_cast<uint8>(level);
    }
    const auto level = static_cast<int>(value->num());
    if (level <= 0 || level > static_cast<int>(levelCap()))
    {
        return 0;
    }
    return static_cast<uint8>(level);
}

auto argInt(const Json& args, const char* key) -> std::optional<int>
{
    const auto* value = args.get(key);
    if (value == nullptr)
    {
        return std::nullopt;
    }
    if (const auto* text = std::get_if<std::string>(&value->value))
    {
        int number = 0;
        const auto [ptr, ec] = std::from_chars(text->data(), text->data() + text->size(), number);
        if (ec != std::errc{} || ptr != text->data() + text->size())
        {
            return std::nullopt;
        }
        return number;
    }
    if (std::get_if<double>(&value->value) == nullptr)
    {
        return std::nullopt;
    }
    const auto number = value->num();
    if (number < -1000000.0 || number > 1000000.0)
    {
        return std::nullopt;
    }
    return static_cast<int>(number);
}

auto readMinutes(const Json& args) -> int
{
    const auto minutes = argInt(args, "minutes");
    if (!minutes || *minutes <= 0)
    {
        return kLeaseMinutes;
    }
    return std::clamp(*minutes, kLeaseFloor, kLeaseCap);
}

auto realInParty(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto person = [](const CParty* party) -> bool
    {
        if (party == nullptr)
        {
            return false;
        }
        for (const auto* member : party->members)
        {
            if (member != nullptr && member->objtype == TYPE_PC && !isPoolChar(member->id))
            {
                return true;
            }
        }
        return false;
    };
    if (person(PChar->PParty))
    {
        return true;
    }
    // withPlayer is updated later in think. A real player in any alliance party counts on this tick.
    if (PChar->PParty->m_PAlliance != nullptr)
    {
        for (auto* party : PChar->PParty->m_PAlliance->partyList)
        {
            if (person(party))
            {
                return true;
            }
        }
    }
    return false;
}

auto holdsRod(const CCharEntity* PChar) -> bool
{
    const auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr)
    {
        return false;
    }
    for (uint8 slot = 1; slot <= bag->GetSize(); ++slot)
    {
        const auto* item = bag->GetItem(slot);
        if (item != nullptr && knownFishingRod(item->getID()))
        {
            return true;
        }
    }
    return false;
}

auto holdsBait(const CCharEntity* PChar) -> bool
{
    const auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr)
    {
        return false;
    }
    for (uint8 slot = 1; slot <= bag->GetSize(); ++slot)
    {
        const auto* item = bag->GetItem(slot);
        if (item != nullptr && knownFishingBait(item->getID()))
        {
            return true;
        }
    }
    return false;
}

auto craftMatches(const Bot& bot, const std::string& skill) -> const char*
{
    if (skill.empty())
    {
        return nullptr;
    }
    const auto want = squash(skill);
    const auto mine = squash(pilotCraftName(bot));
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 8> aliases = { {
        { "wood", "woodworking" }, { "smith", "smithing" }, { "gold", "goldsmithing" }, { "cloth", "clothcraft" },
        { "leather", "leathercraft" }, { "bone", "bonecraft" }, { "cook", "cooking" }, { "alchemy", "alchemy" },
    } };
    auto named = want;
    for (const auto& [alias, full] : aliases)
    {
        if (want == alias)
        {
            named = full;
            break;
        }
    }
    if (named != mine)
    {
        return "not this bot's craft";
    }
    return nullptr;
}

struct City
{
    const char* name;
    xi::ZoneId  zone;
};

constexpr std::array<City, 15> kCities = { {
    { "bastok", xi::ZoneId::BastokMarkets },
    { "bastokmines", xi::ZoneId::BastokMines },
    { "bastokmarkets", xi::ZoneId::BastokMarkets },
    { "portbastok", xi::ZoneId::PortBastok },
    { "sandoria", xi::ZoneId::SouthernSanDoria },
    { "southernsandoria", xi::ZoneId::SouthernSanDoria },
    { "northernsandoria", xi::ZoneId::NorthernSanDoria },
    { "portsandoria", xi::ZoneId::PortSanDoria },
    { "windurst", xi::ZoneId::WindurstWoods },
    { "windurstwoods", xi::ZoneId::WindurstWoods },
    { "windurstwaters", xi::ZoneId::WindurstWaters },
    { "windurstwalls", xi::ZoneId::WindurstWalls },
    { "portwindurst", xi::ZoneId::PortWindurst },
    { "jeuno", xi::ZoneId::LowerJeuno },
    { "lowerjeuno", xi::ZoneId::LowerJeuno },
} };

// zone_settings names. The index is the zone id, so a zone on another map still resolves.
constexpr std::array<std::string_view, 300> kZoneNames = { {
    "unknown",
    "Phanauet_Channel",
    "Carpenters_Landing",
    "Manaclipper",
    "Bibiki_Bay",
    "Uleguerand_Range",
    "Bearclaw_Pinnacle",
    "Attohwa_Chasm",
    "Boneyard_Gully",
    "PsoXja",
    "The_Shrouded_Maw",
    "Oldton_Movalpolos",
    "Newton_Movalpolos",
    "Mine_Shaft_2716",
    "Hall_of_Transference",
    "Abyssea-Konschtat",
    "Promyvion-Holla",
    "Spire_of_Holla",
    "Promyvion-Dem",
    "Spire_of_Dem",
    "Promyvion-Mea",
    "Spire_of_Mea",
    "Promyvion-Vahzl",
    "Spire_of_Vahzl",
    "Lufaise_Meadows",
    "Misareaux_Coast",
    "Tavnazian_Safehold",
    "Phomiuna_Aqueducts",
    "Sacrarium",
    "Riverne-Site_B01",
    "Riverne-Site_A01",
    "Monarch_Linn",
    "Sealions_Den",
    "AlTaieu",
    "Grand_Palace_of_HuXzoi",
    "The_Garden_of_RuHmet",
    "Empyreal_Paradox",
    "Temenos",
    "Apollyon",
    "Dynamis-Valkurm",
    "Dynamis-Buburimu",
    "Dynamis-Qufim",
    "Dynamis-Tavnazia",
    "Diorama_Abdhaljs-Ghelsba",
    "Abdhaljs_Isle-Purgonorgo",
    "Abyssea-Tahrongi",
    "Open_sea_route_to_Al_Zahbi",
    "Open_sea_route_to_Mhaura",
    "Al_Zahbi",
    "none",
    "Aht_Urhgan_Whitegate",
    "Wajaom_Woodlands",
    "Bhaflau_Thickets",
    "Nashmau",
    "Arrapago_Reef",
    "Ilrusi_Atoll",
    "Periqia",
    "Talacca_Cove",
    "Silver_Sea_route_to_Nashmau",
    "Silver_Sea_route_to_Al_Zahbi",
    "The_Ashu_Talif",
    "Mount_Zhayolm",
    "Halvung",
    "Lebros_Cavern",
    "Navukgo_Execution_Chamber",
    "Mamook",
    "Mamool_Ja_Training_Grounds",
    "Jade_Sepulcher",
    "Aydeewa_Subterrane",
    "Leujaoam_Sanctum",
    "Chocobo_Circuit",
    "The_Colosseum",
    "Alzadaal_Undersea_Ruins",
    "Zhayolm_Remnants",
    "Arrapago_Remnants",
    "Bhaflau_Remnants",
    "Silver_Sea_Remnants",
    "Nyzul_Isle",
    "Hazhalm_Testing_Grounds",
    "Caedarva_Mire",
    "Southern_San_dOria_[S]",
    "East_Ronfaure_[S]",
    "Jugner_Forest_[S]",
    "Vunkerl_Inlet_[S]",
    "Batallia_Downs_[S]",
    "La_Vaule_[S]",
    "Everbloom_Hollow",
    "Bastok_Markets_[S]",
    "North_Gustaberg_[S]",
    "Grauberg_[S]",
    "Pashhow_Marshlands_[S]",
    "Rolanberry_Fields_[S]",
    "Beadeaux_[S]",
    "Ruhotz_Silvermines",
    "Windurst_Waters_[S]",
    "West_Sarutabaruta_[S]",
    "Fort_Karugo-Narugo_[S]",
    "Meriphataud_Mountains_[S]",
    "Sauromugue_Champaign_[S]",
    "Castle_Oztroja_[S]",
    "West_Ronfaure",
    "East_Ronfaure",
    "La_Theine_Plateau",
    "Valkurm_Dunes",
    "Jugner_Forest",
    "Batallia_Downs",
    "North_Gustaberg",
    "South_Gustaberg",
    "Konschtat_Highlands",
    "Pashhow_Marshlands",
    "Rolanberry_Fields",
    "Beaucedine_Glacier",
    "Xarcabard",
    "Cape_Teriggan",
    "Eastern_Altepa_Desert",
    "West_Sarutabaruta",
    "East_Sarutabaruta",
    "Tahrongi_Canyon",
    "Buburimu_Peninsula",
    "Meriphataud_Mountains",
    "Sauromugue_Champaign",
    "The_Sanctuary_of_ZiTah",
    "RoMaeve",
    "Yuhtunga_Jungle",
    "Yhoator_Jungle",
    "Western_Altepa_Desert",
    "Qufim_Island",
    "Behemoths_Dominion",
    "Valley_of_Sorrows",
    "Ghoyus_Reverie",
    "RuAun_Gardens",
    "Mordion_Gaol",
    "Abyssea-La_Theine",
    "Outer_RaKaznar_[U2]",
    "Dynamis-Beaucedine",
    "Dynamis-Xarcabard",
    "Beaucedine_Glacier_[S]",
    "Xarcabard_[S]",
    "Castle_Zvahl_Baileys_[S]",
    "Horlais_Peak",
    "Ghelsba_Outpost",
    "Fort_Ghelsba",
    "Yughott_Grotto",
    "Palborough_Mines",
    "Waughroon_Shrine",
    "Giddeus",
    "Balgas_Dais",
    "Beadeaux",
    "Qulun_Dome",
    "Davoi",
    "Monastic_Cavern",
    "Castle_Oztroja",
    "Altar_Room",
    "The_Boyahda_Tree",
    "Dragons_Aery",
    "Castle_Zvahl_Keep_[S]",
    "Throne_Room_[S]",
    "Middle_Delkfutts_Tower",
    "Upper_Delkfutts_Tower",
    "Temple_of_Uggalepih",
    "Den_of_Rancor",
    "Castle_Zvahl_Baileys",
    "Castle_Zvahl_Keep",
    "Sacrificial_Chamber",
    "Garlaige_Citadel_[S]",
    "Throne_Room",
    "Ranguemont_Pass",
    "Bostaunieux_Oubliette",
    "Chamber_of_Oracles",
    "Toraimarai_Canal",
    "Full_Moon_Fountain",
    "Crawlers_Nest_[S]",
    "Zeruhn_Mines",
    "Korroloka_Tunnel",
    "Kuftal_Tunnel",
    "The_Eldieme_Necropolis_[S]",
    "Sea_Serpent_Grotto",
    "VeLugannon_Palace",
    "The_Shrine_of_RuAvitau",
    "Stellar_Fulcrum",
    "LaLoff_Amphitheater",
    "The_Celestial_Nexus",
    "Walk_of_Echoes",
    "Maquette_Abdhaljs-Legion_A",
    "Lower_Delkfutts_Tower",
    "Dynamis-San_dOria",
    "Dynamis-Bastok",
    "Dynamis-Windurst",
    "Dynamis-Jeuno",
    "Outer_RaKaznar_[U3]",
    "King_Ranperres_Tomb",
    "Dangruf_Wadi",
    "Inner_Horutoto_Ruins",
    "Ordelles_Caves",
    "Outer_Horutoto_Ruins",
    "The_Eldieme_Necropolis",
    "Gusgen_Mines",
    "Crawlers_Nest",
    "Maze_of_Shakhrami",
    "Residential_Area_199",
    "Garlaige_Citadel",
    "Cloister_of_Gales",
    "Cloister_of_Storms",
    "Cloister_of_Frost",
    "FeiYin",
    "Ifrits_Cauldron",
    "QuBia_Arena",
    "Cloister_of_Flames",
    "Quicksand_Caves",
    "Cloister_of_Tremors",
    "GM_Home",
    "Cloister_of_Tides",
    "Gustav_Tunnel",
    "Labyrinth_of_Onzozo",
    "Residential_Area_214",
    "Abyssea-Attohwa",
    "Abyssea-Misareaux",
    "Abyssea-Vunkerl",
    "Abyssea-Altepa",
    "Residential_Area_219",
    "Ship_bound_for_Selbina",
    "Ship_bound_for_Mhaura",
    "Provenance",
    "San_dOria-Jeuno_Airship",
    "Bastok-Jeuno_Airship",
    "Windurst-Jeuno_Airship",
    "Kazham-Jeuno_Airship",
    "Ship_bound_for_Selbina_Pirates",
    "Ship_bound_for_Mhaura_Pirates",
    "Throne_Room_[V]",
    "Southern_San_dOria",
    "Northern_San_dOria",
    "Port_San_dOria",
    "Chateau_dOraguille",
    "Bastok_Mines",
    "Bastok_Markets",
    "Port_Bastok",
    "Metalworks",
    "Windurst_Waters",
    "Windurst_Walls",
    "Port_Windurst",
    "Windurst_Woods",
    "Heavens_Tower",
    "RuLude_Gardens",
    "Upper_Jeuno",
    "Lower_Jeuno",
    "Port_Jeuno",
    "Rabao",
    "Selbina",
    "Mhaura",
    "Kazham",
    "Hall_of_the_Gods",
    "Norg",
    "Abyssea-Uleguerand",
    "Abyssea-Grauberg",
    "Abyssea-Empyreal_Paradox",
    "Western_Adoulin",
    "Eastern_Adoulin",
    "Rala_Waterways",
    "Rala_Waterways_U",
    "Yahse_Hunting_Grounds",
    "Ceizak_Battlegrounds",
    "Foret_de_Hennetiel",
    "Yorcia_Weald",
    "Yorcia_Weald_U",
    "Morimar_Basalt_Fields",
    "Marjami_Ravine",
    "Kamihr_Drifts",
    "Sih_Gates",
    "Moh_Gates",
    "Cirdas_Caverns",
    "Cirdas_Caverns_U",
    "Dho_Gates",
    "Woh_Gates",
    "Outer_RaKaznar",
    "Outer_RaKaznar_[U1]",
    "RaKaznar_Inner_Court",
    "RaKaznar_Turris",
    "Gwora-Corridor",
    "Walk_of_Echoes_[P2]",
    "Mog_Garden",
    "Leafallia",
    "Mount_Kamihr",
    "Silver_Knife",
    "Celennia_Memorial_Library",
    "Feretory",
    "286",
    "Maquette_Abdhaljs-Legion_B",
    "Escha_ZiTah",
    "Escha_RuAun",
    "Desuetia_Empyreal_Paradox",
    "Reisenjima",
    "Reisenjima_Henge",
    "Reisenjima_Sanctorium",
    "Dynamis-San_dOria_[D]",
    "Dynamis-Bastok_[D]",
    "Dynamis-Windurst_[D]",
    "Dynamis-Jeuno_[D]",
    "Walk_of_Echoes_[P1]",
    "Gwora-Throne_Room"
} };

auto findZone(const std::string& where) -> std::optional<xi::ZoneId>
{
    const auto key = squash(where);
    if (key.empty())
    {
        return std::nullopt;
    }
    for (const auto& city : kCities)
    {
        if (key == city.name)
        {
            return city.zone;
        }
    }
    static constexpr std::array<City, 8> more = { {
        { "upperjeuno", xi::ZoneId::UpperJeuno },
        { "portjeuno", xi::ZoneId::PortJeuno },
        { "ruludegardens", xi::ZoneId::RuludeGardens },
        { "rulude", xi::ZoneId::RuludeGardens },
        { "selbina", xi::ZoneId::Selbina },
        { "mhaura", xi::ZoneId::Mhaura },
        { "kazham", xi::ZoneId::Kazham },
        { "norg", xi::ZoneId::Norg },
    } };
    for (const auto& city : more)
    {
        if (key == city.name)
        {
            return city.zone;
        }
    }
    if (key == "rabao")
    {
        return xi::ZoneId::Rabao;
    }
    for (uint16 id = 1; id < kZoneNames.size(); ++id)
    {
        if (!kZoneNames[id].empty() && squash(std::string(kZoneNames[id])) == key)
        {
            return static_cast<xi::ZoneId>(id);
        }
    }
    return std::nullopt;
}

auto placeFor(CCharEntity* PChar, const xi::ZoneId zone) -> std::optional<Place>
{
    if (PChar == nullptr)
    {
        return std::nullopt;
    }
    if (zoneutils::GetZone(zone) != nullptr)
    {
        for (const auto& camp : findCamps(PChar->GetMLevel()))
        {
            if (camp.zone == zone && !(camp.pos.x == 0.0f && camp.pos.z == 0.0f))
            {
                return camp;
            }
        }
        if (const auto spot = homeSpot(zone))
        {
            return Place{ zone, *spot };
        }
        return std::nullopt;
    }
    // A zone this process does not run. The landing is the one bestRemoteCamp walks to.
    if (PChar->loc.zone == nullptr)
    {
        return std::nullopt;
    }
    const auto approach = zoneReach(PChar->getZone(), zone);
    if (!approach)
    {
        return std::nullopt;
    }
    return Place{ zone, approach->land };
}

auto memberHere(CCharEntity* PChar, const std::string& name) -> CCharEntity*
{
    if (PChar == nullptr || PChar->PParty == nullptr || name.empty())
    {
        return nullptr;
    }
    const auto folded = lower(name);
    const auto match  = [&](CParty* party) -> CCharEntity*
    {
        if (party == nullptr)
        {
            return nullptr;
        }
        for (auto* member : party->members)
        {
            if (member == nullptr || member->objtype != TYPE_PC)
            {
                continue;
            }
            auto* who = static_cast<CCharEntity*>(member);
            if (lower(who->getName()) == folded)
            {
                return who;
            }
        }
        return nullptr;
    };
    if (auto* found = match(PChar->PParty))
    {
        return found;
    }
    if (PChar->PParty->m_PAlliance != nullptr)
    {
        for (auto* party : PChar->PParty->m_PAlliance->partyList)
        {
            if (auto* found = match(party))
            {
                return found;
            }
        }
    }
    return nullptr;
}

auto notableBag(CCharEntity* PChar) -> std::string
{
    const auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr)
    {
        return {};
    }
    std::string out;
    int         shown = 0;
    for (uint8 slot = 1; slot <= bag->GetSize() && shown < 6; ++slot)
    {
        const auto* item = bag->GetItem(slot);
        if (item == nullptr)
        {
            continue;
        }
        const auto id = item->getID();
        const bool notable = knownFishingRod(id) || knownFishingBait(id) || (id >= 4096 && id <= 4103);
        if (!notable)
        {
            continue;
        }
        if (!out.empty())
        {
            out += ", ";
        }
        out += prettyName(item->getName());
        if (item->getQuantity() > 1)
        {
            out += fmt::format(" x{}", item->getQuantity());
        }
        ++shown;
    }
    return out;
}

auto bagIsFull(const CCharEntity* PChar) -> bool
{
    const auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    return bag != nullptr && bag->GetFreeSlotsCount() == 0;
}

auto freeSlotCount(const CCharEntity* PChar) -> int
{
    const auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    return bag != nullptr ? static_cast<int>(bag->GetFreeSlotsCount()) : -1;
}

auto partyAllied(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->m_PAlliance != nullptr;
}

auto healthy(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && !PChar->isDead() && PChar->GetHPP() == 100 && (PChar->GetMaxMP() == 0 || PChar->GetMPP() == 100);
}

void snapPilot(Pilot& pilot, const CCharEntity* PChar)
{
    // Any join counts for the 20-minute stay, not only a pilot party_accept: think's own accept let the
    // craft-refused-then-leave cycle back in.
    const auto partyNow = PChar->PParty != nullptr ? PChar->PParty->GetPartyID() : 0;
    if (partyNow != 0 && partyNow != pilot.lastParty)
    {
        pilot.joinedAt = timer::now();
    }
    pilot.lastParty  = partyNow;
    pilot.allied     = partyAllied(PChar);
    pilot.dead       = PChar->isDead();
    pilot.inviteFrom = PChar->InvitePending.entity.UniqueNo;
    pilot.bagFull    = bagIsFull(PChar);
}

void rememberHold(Pilot& pilot, const Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    pilot.holding      = true;
    pilot.heldAt       = tick;
    pilot.heldX        = PChar->loc.p.x;
    pilot.heldZ        = PChar->loc.p.z;
    pilot.heldZone     = static_cast<uint16>(PChar->getZone());
    pilot.heldActivity = static_cast<uint8>(bot.activity);
    pilot.heldFish     = bot.fishing.has_value();
    pilot.heldCraft    = bot.crafting.has_value();
    pilot.heldGather   = bot.gather.has_value();
    pilot.heldHead     = bot.headingOut;
}

auto stillHeld(const Pilot& pilot, const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (PChar->loc.zone == nullptr || static_cast<uint16>(PChar->getZone()) != pilot.heldZone)
    {
        return false;
    }
    const float dx = PChar->loc.p.x - pilot.heldX;
    const float dz = PChar->loc.p.z - pilot.heldZ;
    if (dx * dx + dz * dz > 25.0f)
    {
        return false;
    }
    // A fish, craft, or gather trip stands still on purpose. A fight is progress too.
    if (bot.fishing.has_value() || bot.crafting.has_value() || bot.gather.has_value())
    {
        return false;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        return false;
    }
    return static_cast<uint8>(bot.activity) == pilot.heldActivity && bot.fishing.has_value() == pilot.heldFish && bot.crafting.has_value() == pilot.heldCraft &&
           bot.gather.has_value() == pilot.heldGather && bot.headingOut == pilot.heldHead;
}

void dropHold(Bot& bot, Pilot& pilot)
{
    if (pilot.setStay)
    {
        bot.stay = false;
    }
    if (pilot.setFollow)
    {
        bot.followId = 0;
    }
    if (pilot.setRest)
    {
        bot.restNow = false;
    }
    pilot.setStay    = false;
    pilot.setFollow  = false;
    pilot.setRest    = false;
    pilot.holding    = false;
    pilot.lease      = {};
    pilot.reaimAt    = {};
    pilot.claim      = Claim::None;
    pilot.claimFrom  = 0;
}

// The stay, follow, and rest orders this pilot set, except the one the next lease keeps.
// Without this a stay lease that hit its time limit would still hold the bot on the next hunt.
void releaseOrders(Bot& bot, Pilot& pilot, const LeaseKind keep)
{
    if (pilot.setStay && keep != LeaseKind::Stay)
    {
        bot.stay      = false;
        pilot.setStay = false;
    }
    if (pilot.setFollow && keep != LeaseKind::Follow)
    {
        bot.followId    = 0;
        pilot.setFollow = false;
    }
    if (pilot.setRest && keep != LeaseKind::Rest)
    {
        bot.restNow   = false;
        pilot.setRest = false;
    }
}

void endLease(Bot& bot, Pilot& pilot)
{
    releaseOrders(bot, pilot, LeaseKind::None);
    pilot.lease   = {};
    pilot.holding = false;
    pilot.reaimAt = {};
}

auto leaseName(const LeaseKind kind) -> const char*
{
    switch (kind)
    {
        case LeaseKind::Hunt:
            return "hunt_camp";
        case LeaseKind::Travel:
            return "travel";
        case LeaseKind::Follow:
            return "follow";
        case LeaseKind::Stay:
            return "stay";
        case LeaseKind::Rest:
            return "rest";
        case LeaseKind::Fish:
            return "fish";
        case LeaseKind::Craft:
            return "craft";
        case LeaseKind::Gather:
            return "gather";
        case LeaseKind::Keep:
            return "keep_going";
        default:
            return "none";
    }
}

void startLease(Pilot& pilot, Bot& bot, CCharEntity* PChar, const timer::time_point tick, const LeaseKind kind, const int minutes, const uint8 untilLevel,
                const uint16 zone, const uint8 campLevel, std::string label)
{
    releaseOrders(bot, pilot, kind);
    pilot.lease.kind       = kind;
    pilot.lease.until      = tick + std::chrono::minutes(minutes);
    pilot.lease.untilLevel = untilLevel;
    pilot.lease.zone       = zone;
    pilot.lease.campLevel  = campLevel;
    pilot.lease.sawTrip    = false;
    pilot.lease.label      = std::move(label);
    pilot.reaimAt          = {};
    rememberHold(pilot, bot, PChar, tick);
    // keep_going leaves think in charge. The ten-minute stuck rule is for what the pilot asked for.
    pilot.holding = kind != LeaseKind::Keep;
    if (kind == LeaseKind::Hunt || kind == LeaseKind::Travel)
    {
        pilotStretch(bot, PChar, pilot.lease.until);
    }
}

// Null while the lease should keep running. The label is still on the lease when this returns.
auto leaseEnded(Pilot& pilot, const Bot& bot, const CCharEntity* PChar, const timer::time_point tick) -> const char*
{
    auto& lease = pilot.lease;
    if (lease.kind == LeaseKind::None)
    {
        return nullptr;
    }
    if (tick >= lease.until)
    {
        return "time limit";
    }
    switch (lease.kind)
    {
        case LeaseKind::Hunt:
            if (lease.untilLevel > 0 && PChar->GetMLevel() >= lease.untilLevel)
            {
                return "goal reached";
            }
            break;
        case LeaseKind::Travel:
            // In the destination and no longer walking, including a same-zone order.
            if (PChar->loc.zone != nullptr && static_cast<uint16>(PChar->getZone()) == lease.zone && !bot.headingOut)
            {
                return "goal reached";
            }
            break;
        case LeaseKind::Rest:
            if (healthy(PChar))
            {
                return "goal reached";
            }
            break;
        case LeaseKind::Fish:
            if (bot.fishing)
            {
                lease.sawTrip = true;
            }
            else if (lease.sawTrip)
            {
                return "goal reached";
            }
            break;
        case LeaseKind::Craft:
            if (bot.crafting)
            {
                lease.sawTrip = true;
            }
            else if (lease.sawTrip)
            {
                return "goal reached";
            }
            break;
        case LeaseKind::Gather:
            if (bot.gather)
            {
                lease.sawTrip = true;
            }
            else if (lease.sawTrip)
            {
                return "goal reached";
            }
            break;
        default:
            break;
    }
    return nullptr;
}

void keepHunt(Bot& bot, CCharEntity* PChar, Pilot& pilot, const timer::time_point tick)
{
    // ACTIVITIES off: think's hunt pulls. Re-aiming would call the camp picker on a timer.
    if (!settings::get<bool>("bots.ACTIVITIES") || pilot.lease.kind != LeaseKind::Hunt || PChar->PParty != nullptr || PChar->isDead())
    {
        return;
    }
    if (bot.fishing || bot.crafting || bot.gather || bot.activity != Activity::None)
    {
        return;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        return;
    }
    // Still walking to the camp zone. think owns that. Once there, the solo activity has to start.
    if (bot.returnCamp && PChar->loc.zone != nullptr && PChar->getZone() != bot.returnCamp->zone)
    {
        return;
    }
    if (pilot.reaimAt != timer::time_point{} && tick < pilot.reaimAt)
    {
        return;
    }
    pilot.reaimAt = tick + std::chrono::seconds(30);
    pilotDropHead(bot, PChar);
    const auto  asked   = pilot.lease.campLevel;
    const char* refused = pilotCamp(bot, PChar, tick, asked);
    if (refused != nullptr && asked != 0)
    {
        refused = pilotCamp(bot, PChar, tick, 0);
    }
    if (refused == nullptr)
    {
        pilotStretch(bot, PChar, pilot.lease.until);
    }
}

auto buildState(const Bot& bot, CCharEntity* PChar, const Pilot& pilot, const timer::time_point tick) -> std::string
{
    const auto sub  = PChar->GetSJob() != xi::Job::NONE && PChar->GetSLevel() > 0
                          ? fmt::format("{}/{}", jobAbbrev(PChar->GetMJob()), jobAbbrev(PChar->GetSJob()))
                          : std::string(jobAbbrev(PChar->GetMJob()));
    const auto levels = PChar->GetSLevel() > 0 ? fmt::format("{} sub {}", PChar->GetMLevel(), PChar->GetSLevel()) : fmt::format("{}", PChar->GetMLevel());
    const auto zone   = PChar->loc.zone != nullptr ? prettyName(PChar->loc.zone->getName()) : std::string("somewhere");

    std::string doing = "idle";
    if (PChar->isDead())
    {
        doing = "dead";
    }
    else if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        const auto* target = PChar->GetBattleTarget();
        doing              = target != nullptr ? fmt::format("fighting {}", prettyName(target->getName())) : std::string("fighting");
    }
    else if (bot.fishing)
    {
        doing = fmt::format("fishing at {}", bot.fishing->area.empty() ? bot.fishing->zoneName : bot.fishing->area);
    }
    else if (bot.crafting)
    {
        doing = "crafting";
    }
    else if (bot.gather)
    {
        doing = fmt::format("gathering at {}", bot.gather->pointName);
    }
    else if (bot.headingOut && bot.returnCamp)
    {
        doing = "heading to a camp";
    }
    else if (bot.activity == Activity::Solo)
    {
        doing = "hunting";
    }
    else if (bot.activity == Activity::Seeking)
    {
        doing = "seeking a party";
    }
    else if (bot.stay)
    {
        doing = "staying";
    }
    else if (bot.restNow)
    {
        doing = "resting";
    }

    std::string roster = "none";
    if (PChar->PParty != nullptr)
    {
        roster.clear();
        const auto addParty = [&](CParty* party)
        {
            if (party == nullptr)
            {
                return;
            }
            for (const auto* member : party->members)
            {
                if (member == nullptr || member->objtype != TYPE_PC)
                {
                    continue;
                }
                const auto* who = static_cast<const CCharEntity*>(member);
                if (!roster.empty())
                {
                    roster += ", ";
                }
                roster += fmt::format("{} {}{} {}", who->getName(), jobAbbrev(who->GetMJob()), who->GetMLevel(), isPoolChar(who->id) ? "bot" : "player");
            }
        };
        addParty(PChar->PParty);
        if (PChar->PParty->m_PAlliance != nullptr)
        {
            for (auto* party : PChar->PParty->m_PAlliance->partyList)
            {
                if (party != PChar->PParty)
                {
                    addParty(party);
                }
            }
        }
        if (roster.empty())
        {
            roster = "none";
        }
    }

    const char* party = "none";
    if (PChar->PParty != nullptr)
    {
        party = realInParty(PChar) ? "with a player" : "bots";
    }
    const auto why   = pilot.askWhy.empty() ? std::string("idle") : pilot.askWhy;
    const bool partyEvent = why.starts_with("party changed") || why.starts_with("invite changed");
    const bool showBag    = why == "idle" || why.starts_with("bag full");
    auto       state = fmt::format("Event: {}.\n{} {} {} in {}. HP {} MP {}. Doing: {}. Party: {}. Bag free: {}.", why, bot.name, sub, levels, zone,
                                   PChar->GetHPP(), PChar->GetMPP(), doing, party, freeSlotCount(PChar));
    if (partyEvent && roster != "none")
    {
        state += "\nWith: " + roster;
    }
    if (PChar->InvitePending.entity.UniqueNo != 0)
    {
        const auto* from = zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo);
        const auto  who  = from != nullptr ? from->getName() : std::string("someone");
        state += PChar->InvitePending.kind == PartyKind::Alliance ? fmt::format("\nInvite: alliance from {}.", who)
                                                                  : fmt::format("\nInvite: party from {}.", who);
    }
    if (showBag)
    {
        auto bagText = notableBag(PChar);
        if (hasPrismaticHourglass(bot))
        {
            if (!bagText.empty())
            {
                bagText += ", ";
            }
            bagText += "prismatic hourglass";
        }
        if (!bagText.empty())
        {
            state += "\nBag: " + bagText + ".";
        }
        // A new character has the craft name but no skill or materials: every pilot's first ask
        // after the fresh start was a refused craft (test, Dec 1).
        state += PChar->GetMLevel() < 10 ? fmt::format("\nCraft: {} (untrained, no materials yet).", pilotCraftName(bot))
                                         : fmt::format("\nCraft: {}.", pilotCraftName(bot));
    }
    if (why == "idle" && !pilot.lines.empty())
    {
        state += "\nHeard: " + pilot.lines.back() + ".";
    }
    if (pilot.lease.kind != LeaseKind::None && tick < pilot.lease.until)
    {
        const auto left = std::chrono::duration_cast<std::chrono::minutes>(pilot.lease.until - tick).count();
        state += fmt::format("\nLease: {} ({}), {} min left.", leaseName(pilot.lease.kind), pilot.lease.label, left);
    }
    if (!pilot.refused.empty())
    {
        state += fmt::format("\nRefused: {}.", pilot.refused);
    }
    if (pilot.failed)
    {
        state += "\nLast request failed.";
    }
    return clip(std::move(state), kStateCap);
}

auto modelName() -> std::string
{
    auto name = orbPilotModel();
    if (name.empty())
    {
        name = settings::get<std::string>("bots.LLM_MODEL");
    }
    return name;
}

void queueAsk(const Bot& bot, CCharEntity* PChar, Pilot& pilot, const timer::time_point tick)
{
    ensureWorker();
    std::string system(kSystem);
    const auto  nameAt = system.find("{}");
    if (nameAt != std::string::npos)
    {
        system.replace(nameAt, 2, bot.name);
    }
    if (pilot.askWhy.empty())
    {
        pilot.askWhy = "idle";
    }
    const auto state  = buildState(bot, PChar, pilot, tick);
    const auto model  = modelName();
    std::string modelField;
    if (!model.empty())
    {
        modelField = fmt::format(R"("model":"{}",)", escape(model));
    }
    const auto tokens = 200 + std::max(0, static_cast<int>(settingOr<int32>("bots.LLM_THINK_TOKENS", 0)));
    auto       body   = fmt::format(
        R"({{{}"messages":[{{"role":"system","content":"{}"}},{{"role":"user","content":"{}"}}],"tools":{},"tool_choice":"required","max_tokens":{},"temperature":0}})",
        modelField, escape(system), escape(state), kTools, tokens);

    {
        std::lock_guard lock(shared.mutex);
        shared.jobs.push_back(Job{ bot.charId, pilotEpoch(bot.charId), std::move(body) });
        shared.wake.notify_one();
    }
    pilot.inFlight = true;
    pilot.lastSent = tick;
    pilot.event    = false;
    pilot.askWhy.clear();
    pilot.sent.push_back(tick);
    while (!pilot.sent.empty() && tick - pilot.sent.front() > std::chrono::hours(1))
    {
        pilot.sent.pop_front();
    }
}

auto underCap(Pilot& pilot, const timer::time_point tick, const std::string& name) -> bool
{
    while (!pilot.sent.empty() && tick - pilot.sent.front() > std::chrono::hours(1))
    {
        pilot.sent.pop_front();
    }
    if (pilot.sent.size() < orbPilotMaxPerHour())
    {
        pilot.capLogged = false;
        return true;
    }
    if (!pilot.capLogged)
    {
        pilot.capLogged = true;
        showLine(fmt::format("bots: pilot {}: hourly cap", name));
    }
    return false;
}

struct PilotRates
{
    std::deque<timer::time_point>                 decisions;
    std::deque<std::pair<timer::time_point, int>> tokens;
};

auto rates() -> PilotRates&
{
    static auto& held = *new PilotRates;
    return held;
}

void pruneRates(const timer::time_point tick)
{
    auto& rate = rates();
    while (!rate.decisions.empty() && tick - rate.decisions.front() > std::chrono::hours(1))
    {
        rate.decisions.pop_front();
    }
    while (!rate.tokens.empty() && tick - rate.tokens.front().first > std::chrono::hours(1))
    {
        rate.tokens.pop_front();
    }
}

void noteDecision(const timer::time_point tick)
{
    pruneRates(tick);
    rates().decisions.push_back(tick);
}

void noteTokens(const timer::time_point tick, const int tokens)
{
    if (tokens <= 0)
    {
        return;
    }
    pruneRates(tick);
    rates().tokens.push_back({ tick, tokens });
}

auto pilotRateNote() -> std::string
{
    if (!orbPilotOn())
    {
        return {};
    }
    const auto tick = timer::now();
    pruneRates(tick);
    int64 tokens = 0;
    for (const auto& sample : rates().tokens)
    {
        tokens += sample.second;
    }
    return fmt::format(", pilot {} decisions/hour, {} tokens/hour", rates().decisions.size(), tokens);
}

void logDecision(const std::string& name, const std::string& tool, const std::string& args, const std::string& reason)
{
    const auto why = reason.empty() ? std::string("no reason") : reason;
    showLine(fmt::format("bots: pilot {}: {}({}) — {}", name, tool, args, why));
}

void logRefused(const std::string& name, const std::string& tool, const char* why)
{
    const auto reason = why != nullptr ? why : "can't";
    showLine(fmt::format("bots: pilot {}: {} refused ({})", name, tool, reason));
}

auto apply(Bot& bot, PacketSystem& packets, CCharEntity* PChar, Pilot& pilot, const Decision& decision, const timer::time_point tick) -> void
{
    if (decision.illegal)
    {
        showLine(fmt::format("bots: pilot {}: ignored {} (not allowed)", bot.name, decision.tool.empty() ? "reply" : decision.tool));
        return;
    }
    auto parsed = JsonReader(decision.args.empty() ? std::string("{}") : decision.args).read();
    if (!parsed)
    {
        pilot.failed = true;
        return;
    }
    const auto& args   = *parsed;
    const auto  reason = decision.reason;
    const auto  tool   = decision.tool;
    const auto  textOf = [&](const char* key) { return clip(oneLine(argText(args, key)), kSayCap); };
    const char* refused = nullptr;
    std::string shown;

    const auto minutesOf = [&]() { return readMinutes(args); };
    const auto leaseText = [&](const int minutes) { return fmt::format("{} min", minutes); };

    if (tool == "keep_going")
    {
        const bool running = pilot.lease.kind != LeaseKind::None && tick < pilot.lease.until;
        if (running)
        {
            // A player spoke during a lease. keep_going leaves that lease and its orders alone.
            shown = fmt::format("{} {}", leaseName(pilot.lease.kind), pilot.lease.label);
        }
        else if (!PChar->isDead())
        {
            const auto minutes = minutesOf();
            shown              = leaseText(minutes);
            startLease(pilot, bot, PChar, tick, LeaseKind::Keep, minutes, 0, 0, 0, shown);
        }
    }
    else if (tool == "stay")
    {
        const auto minutes = minutesOf();
        if (realInParty(PChar))
        {
            refused = "in a real player's party";
        }
        else
        {
            bot.stay        = true;
            bot.followId    = 0;
            pilot.setStay   = true;
            pilot.setFollow = false;
            shown           = leaseText(minutes);
            startLease(pilot, bot, PChar, tick, LeaseKind::Stay, minutes, 0, 0, 0, shown);
        }
    }
    else if (tool == "rest")
    {
        const auto minutes = minutesOf();
        if (PChar->isDead())
        {
            refused = "dead";
        }
        else if (realInParty(PChar))
        {
            refused = "in a real player's party";
        }
        else if (healthy(PChar))
        {
            refused = "already healthy";
        }
        else
        {
            bot.restNow   = true;
            pilot.setRest = true;
            shown         = leaseText(minutes);
            startLease(pilot, bot, PChar, tick, LeaseKind::Rest, minutes, 0, 0, 0, shown);
        }
    }
    else if (tool == "follow")
    {
        const auto name    = argText(args, "name");
        const auto minutes = minutesOf();
        auto*      who     = memberHere(PChar, name);
        if (realInParty(PChar))
        {
            refused = "in a real player's party";
        }
        else if (who == nullptr)
        {
            refused = "not in the party";
        }
        else
        {
            bot.followId    = who->id;
            bot.stay        = false;
            pilot.setFollow = true;
            pilot.setStay   = false;
            shown           = fmt::format("{}, {}", name, leaseText(minutes));
            startLease(pilot, bot, PChar, tick, LeaseKind::Follow, minutes, 0, 0, 0, shown);
        }
    }
    else if (tool == "hunt_camp")
    {
        const auto level   = argLevel(args);
        const auto minutes = minutesOf();
        uint8      untilLevel = 0;
        if (const auto until = argInt(args, "until"); until && *until > 0 && *until <= static_cast<int>(levelCap()))
        {
            if (*until <= static_cast<int>(PChar->GetMLevel()))
            {
                refused = "already that level";
            }
            else
            {
                untilLevel = static_cast<uint8>(*until);
            }
        }
        if (refused == nullptr)
        {
            refused = pilotCamp(bot, PChar, tick, level);
        }
        if (refused == nullptr)
        {
            if (level != 0)
            {
                shown = fmt::format("level {}", level);
            }
            if (untilLevel != 0)
            {
                if (!shown.empty())
                {
                    shown += ", ";
                }
                shown += fmt::format("until {}", untilLevel);
            }
            if (!shown.empty())
            {
                shown += ", ";
            }
            shown += leaseText(minutes);
            startLease(pilot, bot, PChar, tick, LeaseKind::Hunt, minutes, untilLevel, 0, level, shown);
        }
    }
    else if (tool == "travel")
    {
        const auto where   = argText(args, "where");
        const auto minutes = minutesOf();
        const auto zone    = findZone(where);
        if (!zone)
        {
            refused = "unknown zone";
        }
        else if (PChar->loc.zone != nullptr && PChar->getZone() == *zone)
        {
            refused = "already there";
        }
        else if (const auto place = placeFor(PChar, *zone))
        {
            refused = pilotTravel(bot, PChar, *place, tick);
            if (refused == nullptr)
            {
                shown = fmt::format("{}, {}", where, leaseText(minutes));
                startLease(pilot, bot, PChar, tick, LeaseKind::Travel, minutes, 0, static_cast<uint16>(*zone), 0, shown);
            }
        }
        else
        {
            refused = "no stand";
        }
    }
    else if (tool == "fish")
    {
        const auto minutes = minutesOf();
        if (bot.citizen)
        {
            refused = "stays in town";
        }
        else if (bot.withPlayer || realInParty(PChar))
        {
            refused = "in a real player's party";
        }
        else if (PChar->PParty != nullptr)
        {
            refused = "in a party";
        }
        else if (!holdsRod(PChar))
        {
            refused = "no rod";
        }
        else if (!holdsBait(PChar))
        {
            refused = "no bait";
        }
        else if (!startFishing(bot, PChar, tick, true))
        {
            refused = "can't fish";
        }
        else
        {
            pilotArmFish(bot, PChar, tick);
            shown = leaseText(minutes);
            startLease(pilot, bot, PChar, tick, LeaseKind::Fish, minutes, 0, 0, 0, shown);
        }
    }
    else if (tool == "craft")
    {
        const auto skill   = argText(args, "skill");
        const auto minutes = minutesOf();
        if (const char* why = craftMatches(bot, skill))
        {
            refused = why;
        }
        else if (bot.citizen)
        {
            refused = "stays in town";
        }
        else if (bot.withPlayer || realInParty(PChar))
        {
            refused = "in a real player's party";
        }
        else if (PChar->PParty != nullptr)
        {
            refused = "in a party";
        }
        else if (!startCrafting(bot, PChar, tick, true))
        {
            refused = "can't craft";
        }
        else
        {
            pilotArmCraft(bot, PChar, tick);
            shown = skill.empty() ? leaseText(minutes) : fmt::format("{}, {}", skill, leaseText(minutes));
            startLease(pilot, bot, PChar, tick, LeaseKind::Craft, minutes, 0, 0, 0, shown);
        }
    }
    else if (tool == "gather")
    {
        const auto minutes = minutesOf();
        refused             = pilotGather(bot, PChar, tick);
        if (refused == nullptr)
        {
            shown = leaseText(minutes);
            startLease(pilot, bot, PChar, tick, LeaseKind::Gather, minutes, 0, 0, 0, shown);
        }
    }
    else if (tool == "party_invite")
    {
        const auto name = argText(args, "name");
        shown           = name;
        auto* who       = zoneutils::GetCharByName(name);
        if (who == nullptr)
        {
            refused = "not here";
        }
        else if (who->id == PChar->id)
        {
            refused = "that's me";
        }
        else if (groupedWith(PChar, who->id))
        {
            refused = "already grouped";
        }
        else if (PChar->PParty != nullptr && PChar->PParty->GetLeader() != PChar)
        {
            refused = "not the leader";
        }
        else if (PChar->PParty != nullptr && (PChar->PParty->IsFull() || PChar->PParty->members.size() >= 6))
        {
            refused = "party full";
        }
        else if (charZoning(PChar) || charZoning(who))
        {
            refused = "zoning";
        }
        else
        {
            int lo     = 1;
            int hi     = 0;
            int center = static_cast<int>(PChar->GetMLevel());
            if (PChar->PParty != nullptr)
            {
                lo = 255;
                hi = 0;
                for (const auto* member : PChar->PParty->members)
                {
                    if (member == nullptr)
                    {
                        continue;
                    }
                    lo = std::min(lo, static_cast<int>(member->GetMLevel()));
                    hi = std::max(hi, static_cast<int>(member->GetMLevel()));
                }
            }
            if (!fitsBand(center, lo, hi, static_cast<int>(who->GetMLevel())))
            {
                refused = "level range";
            }
            else
            {
                bot.invites.push_back(who->getName());
                noteInvitesChanged();
            }
        }
    }
    else if (tool == "party_accept" || tool == "party_decline" || tool == "alliance_accept" || tool == "alliance_decline")
    {
        const bool alliance = tool.starts_with("alliance");
        const bool accept   = tool.ends_with("accept");
        const bool pending  = PChar->InvitePending.entity.UniqueNo != 0;
        const bool isAlly   = pending && PChar->InvitePending.kind == PartyKind::Alliance;
        if (!pending || isAlly != alliance)
        {
            refused = alliance ? "no alliance invite" : "no party invite";
        }
        else if (accept && alliance && !allianceOn())
        {
            refused = "ALLIANCE is off";
        }
        else if (accept && alliance && (PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar))
        {
            refused = "not the party leader";
        }
        else if (accept && alliance && isPoolChar(PChar->InvitePending.entity.UniqueNo) && !keyAllianceAccepts(bot, PChar->InvitePending.entity.UniqueNo))
        {
            refused = "alliance rules";
        }
        else if (accept)
        {
            if (const char* why = pilotInviteBlock(bot, PChar, tick))
            {
                refused = why;
            }
            else
            {
                pilot.claim     = alliance ? Claim::AcceptAlliance : Claim::AcceptParty;
                pilot.claimFrom = PChar->InvitePending.entity.UniqueNo;
                pilot.joinedAt  = tick;
            }
        }
        else
        {
            pilot.claim     = alliance ? Claim::DeclineAlliance : Claim::DeclineParty;
            pilot.claimFrom = PChar->InvitePending.entity.UniqueNo;
        }
    }
    else if (tool == "party_leave")
    {
        if (PChar->PParty == nullptr)
        {
            refused = "no party";
        }
        else if (bot.withPlayer || realInParty(PChar))
        {
            refused = "a real player is in the party";
        }
        // Accept, craft refused in the party, leave to craft, accept the next invite: that churned every few minutes.
        else if (pilot.joinedAt != timer::time_point{} && tick - pilot.joinedAt < kStayJoined)
        {
            refused = "just joined this party";
        }
        else
        {
            leaveParty(bot, packets);
            endLease(bot, pilot);
        }
    }
    else if (tool == "log_out")
    {
        if (bot.citizen)
        {
            refused = "stays in town";
        }
        else if (bot.withPlayer || realInParty(PChar))
        {
            refused = "in a real player's party";
        }
        else
        {
            if (PChar->PParty != nullptr)
            {
                leaveParty(bot, packets);
            }
            if (bot.sessionEnds == timer::time_point{} || bot.sessionEnds > tick)
            {
                bot.sessionEnds = tick;
            }
            endLease(bot, pilot);
            // A stretched hunt would keep returnUntil set, and logout waits until that walk is done.
            pilotRelease(bot, packets, tick);
        }
    }
    else if (tool == "say" || tool == "tell" || tool == "party_chat" || tool == "linkshell_chat")
    {
        const auto text = textOf("text");
        const auto name = argText(args, "name");
        shown           = tool == "tell" ? fmt::format("{}, {}", name, text) : text;
        if (text.empty())
        {
            refused = "empty";
        }
        else if (tool == "say")
        {
            if (!sayCanned(bot, text))
            {
                refused = "can't say";
            }
        }
        else if (tool == "tell")
        {
            if (name.empty())
            {
                refused = "no name";
            }
            else
            {
                tell(bot, name, text);
            }
        }
        else if (tool == "party_chat")
        {
            if (PChar->PParty == nullptr)
            {
                refused = "no party";
            }
            else
            {
                partySay(bot, text);
            }
        }
        else if (!linkshellSay(bot, text))
        {
            refused = "no linkshell";
        }
    }
    else
    {
        showLine(fmt::format("bots: pilot {}: ignored {} (not allowed)", bot.name, tool));
        return;
    }

    if (refused != nullptr)
    {
        pilot.refused = fmt::format("{} ({})", tool, refused);
        logRefused(bot.name, tool, refused);
        return;
    }
    pilot.refused.clear();
    logDecision(bot.name, tool, shown, reason);
}

void takeResult(Bot& bot, PacketSystem& packets, CCharEntity* PChar, Pilot& pilot, const timer::time_point tick)
{
    std::optional<Decision> decision;
    {
        std::lock_guard lock(shared.mutex);
        const auto      epoch = pilotEpoch(bot.charId);
        for (std::size_t i = 0; i < shared.resultIds.size();)
        {
            if (shared.resultIds[i] != bot.charId)
            {
                ++i;
                continue;
            }
            auto got = std::move(shared.results[i]);
            shared.resultIds.erase(shared.resultIds.begin() + static_cast<std::ptrdiff_t>(i));
            shared.results.erase(shared.results.begin() + static_cast<std::ptrdiff_t>(i));
            // A result from a login that already ended. The ask now in flight is a different epoch.
            if (got.epoch == epoch)
            {
                decision = std::move(got);
            }
        }
    }
    if (!decision)
    {
        return;
    }
    pilot.inFlight = false;
    noteTokens(tick, decision->tokens);
    if (!decision->ok)
    {
        pilot.failed = true;
        showLine(fmt::format("bots: pilot {}: no decision (HTTP {})", bot.name, decision->status));
        return;
    }
    pilot.failed = false;
    if (pilot.yieldUntil != timer::time_point{} && tick < pilot.yieldUntil)
    {
        return;
    }
    noteDecision(tick);
    apply(bot, packets, PChar, pilot, *decision, tick);
}

void noteLines(const Bot& bot, const Heard& heard)
{
    if (heard.from.empty() || lower(heard.from) == lower(bot.name))
    {
        return;
    }
    const bool tell  = heard.kind == MESSAGE_TELL;
    const bool party = heard.kind == MESSAGE_PARTY || heard.kind == MESSAGE_NS_PARTY;
    const bool say   = (heard.kind == MESSAGE_SAY || heard.kind == MESSAGE_NS_SAY) && lower(heard.text).find(lower(bot.name)) != std::string::npos;
    if (!tell && !party && !say)
    {
        return;
    }
    const char* tag = tell ? "Tell" : party ? "Party" : "Say";
    auto&       lines = pilotOf(bot.charId).lines;
    lines.push_back(clip(fmt::format("[{}] {}: {}", tag, heard.from, oneLine(heard.text)), kLineCap));
    while (lines.size() > 6)
    {
        lines.pop_front();
    }
    // A tell, a say that names the bot, or a party line that names it (or a party of two), from a
    // name that is not in the pool. Other party chatter is kept for the state and asks nothing.
    const auto* PChar   = bot.entity();
    const bool  partyTo = party && (lower(heard.text).find(lower(bot.name)) != std::string::npos ||
                                   (PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->members.size() <= 2));
    if ((tell || partyTo || say) && !isPoolName(heard.from))
    {
        auto& pilot = pilotOf(bot.charId);
        pilot.event = true;
        if (pilot.askWhy.empty())
        {
            pilot.askWhy = clip(fmt::format("player spoke: [{}] {}: {}", tag, heard.from, oneLine(heard.text)), 120);
        }
    }
}

} // namespace

auto pilotMinuteNote() -> std::string
{
    return pilotRateNote();
}

auto pilotNamed(const std::string& name) -> bool
{
    return isPilot(name);
}

auto pilotDecisionPending(const Bot& bot) -> bool
{
    if (!isPilot(bot.name))
    {
        return false;
    }
    const auto it = pilots().find(bot.charId);
    if (it == pilots().end())
    {
        return false;
    }
    const auto& pilot = it->second;
    return pilot.inFlight || pilot.event || pilot.claim != Claim::None;
}

void notePilotPool(const std::vector<PoolEntry>& pool)
{
    // Names are kept even while the switch is off, so a later reload can tell a bot from a player.
    rememberPoolNames(pool);
    if (!orbPilotOn())
    {
        return;
    }
    const auto& list = pilotList();
    for (std::size_t i = 0; i < list.written.size(); ++i)
    {
        const bool found = std::ranges::any_of(pool, [&](const PoolEntry& entry) { return lower(entry.name) == list.folded[i]; });
        if (!found)
        {
            ShowWarningFmt("bots: pilot {}: no pool row", list.written[i]);
        }
    }
}

void pilotOnLevel(const Bot& bot)
{
    // A level-up is not its own ask. A hunt lease ends when its until-level is reached.
    if (!isPilot(bot.name))
    {
        return;
    }
}

void pilotOnChat(const Bot& bot, const Heard& heard)
{
    if (!isPilot(bot.name))
    {
        return;
    }
    noteLines(bot, heard);
}

auto pilotTakeInvite(Bot& bot, PacketSystem& packets, const timer::time_point tick) -> bool
{
    if (!isPilot(bot.name))
    {
        return false;
    }
    auto& pilot = pilotOf(bot.charId);
    auto* PChar = bot.entity();
    const auto clearClaim = [&]()
    {
        pilot.claim     = Claim::None;
        pilot.claimFrom = 0;
    };
    if (pilot.claim != Claim::None)
    {
        const bool gone     = PChar == nullptr || PChar->InvitePending.entity.UniqueNo == 0;
        const bool other    = !gone && PChar->InvitePending.entity.UniqueNo != pilot.claimFrom;
        const bool alliance = !gone && PChar->InvitePending.kind == PartyKind::Alliance;
        const bool wantAlly = pilot.claim == Claim::AcceptAlliance || pilot.claim == Claim::DeclineAlliance;
        if (gone || other || alliance != wantAlly)
        {
            // A's accept must not land on B. A new invite is held below while a request is in flight.
            clearClaim();
        }
        else
        {
            const bool accept = pilot.claim == Claim::AcceptParty || pilot.claim == Claim::AcceptAlliance;
            const auto tool   = alliance ? "alliance_accept" : "party_accept";
            if (!accept)
            {
                clearClaim();
                declineInvite(bot, packets);
                pilot.skipParty = true;
                return true;
            }
            // Zoning inserts a party row that is already there. Keep the claim and try again.
            if (charZoning(PChar))
            {
                return true;
            }
            if (const char* why = pilotInviteBlock(bot, PChar, tick))
            {
                clearClaim();
                logRefused(bot.name, tool, why);
                return false;
            }
            if (!alliance && PChar->PParty != nullptr)
            {
                clearClaim();
                logRefused(bot.name, tool, "already in a party");
                return false;
            }
            if (alliance && (PChar->PParty == nullptr || PChar->PParty->m_PAlliance != nullptr))
            {
                clearClaim();
                logRefused(bot.name, tool, PChar->PParty == nullptr ? "no party" : "already allied");
                return false;
            }
            if (!takeInvite(bot, packets, tick))
            {
                return true;
            }
            clearClaim();
            pilot.skipParty = true;
            return true;
        }
    }
    // An answer is on the way. Block the accept and the decline only. The caller still sends invites.
    return pilot.inFlight && PChar != nullptr && PChar->InvitePending.entity.UniqueNo != 0;
}

auto pilotHoldsStay(const Bot& bot) -> bool
{
    return isPilot(bot.name) && bot.stay;
}

void pilotOnLogout(const uint32 charId)
{
    dropPilot(charId);
}

void pilotThink(Bot& bot, PacketSystem& packets, const timer::time_point tick)
{
    if (!isPilot(bot.name))
    {
        // The switch went off, or the name left the list. Drop the orders this pilot set, and the session.
        if (!pilots().empty() && pilots().contains(bot.charId))
        {
            dropHold(bot, pilotOf(bot.charId));
            dropPilot(bot.charId);
        }
        return;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->PAI == nullptr)
    {
        return;
    }
    auto& pilot = pilotOf(bot.charId);

    // The first look only records the baseline. skipParty means the invite chain changed the party.
    if (!pilot.seen)
    {
        pilot.seen = true;
    }
    else
    {
        const auto partyId = PChar->PParty != nullptr ? PChar->PParty->GetPartyID() : 0;
        const auto invite  = PChar->InvitePending.entity.UniqueNo;
        const bool ownParty = pilot.skipParty;
        pilot.skipParty = false;
        // A latched "player spoke" does not hide a stop that comes after it. The stop leads, the line stays.
        const bool  talkPending = pilot.event && pilot.askWhy.starts_with("player spoke");
        const bool  open        = !pilot.event || talkPending;
        std::string stopWhy;
        if (PChar->isDead() && !pilot.dead)
        {
            stopWhy = "died";
        }
        else if (!ownParty && open && (partyId != pilot.lastParty || partyAllied(PChar) != pilot.allied))
        {
            stopWhy = "party changed";
        }
        else if (!ownParty && open && invite != pilot.inviteFrom)
        {
            stopWhy = "invite changed";
        }
        else if (open && bagIsFull(PChar) && !pilot.bagFull)
        {
            stopWhy = "bag full";
        }
        else if (open)
        {
            if (const char* stop = leaseEnded(pilot, bot, PChar, tick))
            {
                stopWhy = clip(fmt::format("{} ({} {})", stop, leaseName(pilot.lease.kind), pilot.lease.label), 160);
            }
        }
        if (!stopWhy.empty())
        {
            pilot.askWhy = talkPending ? clip(fmt::format("{}; {}", stopWhy, pilot.askWhy), 240) : stopWhy;
            pilot.event  = true;
        }
    }

    // A player talking does not cancel the lease. The other stops do.
    const bool talk = pilot.event && pilot.askWhy.starts_with("player spoke");
    if (pilot.event && !talk)
    {
        endLease(bot, pilot);
    }

    if (pilot.holding && tick - pilot.heldAt >= std::chrono::minutes(10))
    {
        if (stillHeld(pilot, bot, PChar))
        {
            pilotRelease(bot, packets, tick);
            dropHold(bot, pilot);
            endLease(bot, pilot);
            pilot.yieldUntil = tick + std::chrono::minutes(10);
            if (!pilot.event)
            {
                pilot.askWhy.clear();
            }
            showLine(fmt::format("bots: pilot {}: stuck, think takes over", bot.name));
        }
        else
        {
            pilot.holding = false;
        }
    }

    const bool yielding = pilot.yieldUntil != timer::time_point{} && tick < pilot.yieldUntil;
    if (!yielding)
    {
        pilot.yieldUntil = {};
        takeResult(bot, packets, PChar, pilot, tick);
        const bool talkNow = pilot.event && pilot.askWhy.starts_with("player spoke");
        if (pilot.event && !talkNow)
        {
            // A stop that arrived while the request was in flight beats that answer.
            endLease(bot, pilot);
        }
    }
    else if (pilot.inFlight)
    {
        std::lock_guard lock(shared.mutex);
        const auto      epoch = pilotEpoch(bot.charId);
        for (std::size_t i = 0; i < shared.resultIds.size();)
        {
            if (shared.resultIds[i] != bot.charId)
            {
                ++i;
                continue;
            }
            const int  tokens = shared.results[i].tokens;
            const bool mine   = shared.results[i].epoch == epoch;
            shared.resultIds.erase(shared.resultIds.begin() + static_cast<std::ptrdiff_t>(i));
            shared.results.erase(shared.results.begin() + static_cast<std::ptrdiff_t>(i));
            if (mine)
            {
                pilot.inFlight = false;
                noteTokens(tick, tokens);
            }
        }
    }

    const bool loggingOut = bot.sessionEnds != timer::time_point{} && bot.sessionEnds <= tick;
    const bool leaseOn    = pilot.lease.kind != LeaseKind::None && tick < pilot.lease.until;
    const auto gap        = std::chrono::seconds(orbPilotSeconds());
    const bool idleDue    = !leaseOn && !PChar->isDead() && !loggingOut && (pilot.lastSent == timer::time_point{} || tick - pilot.lastSent >= gap);
    const bool cooled     = !pilot.failed || pilot.lastSent == timer::time_point{} || tick - pilot.lastSent >= gap;
    // A running lease is not polled. An event, or idle time, is.
    if (!yielding && !loggingOut && !pilot.inFlight && cooled && (pilot.event || idleDue) && underCap(pilot, tick, bot.name))
    {
        queueAsk(bot, PChar, pilot, tick);
    }
    else if (!yielding && leaseOn && pilot.lease.kind == LeaseKind::Hunt && !pilot.event)
    {
        keepHunt(bot, PChar, pilot, tick);
    }

    snapPilot(pilot, PChar);
}

} // namespace bots
