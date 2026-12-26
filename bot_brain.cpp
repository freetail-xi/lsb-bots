//
// The party brain: the chat model turns a party member's line into bot actions through tool calls.
//
//   One request per line, with the party's recent chat, the roster (each bot's spells, songs, rolls,
//   avatars and standing instructions) and a fixed set of tools. keep_up and stop_using set standing
//   instructions that every job's behaviour follows until told otherwise. The model may pick a bot
//   that can't do the job or name a spell loosely, so every call is checked here and handed to a bot
//   that can do it, or answered with why nobody can; what was done goes back as the reply's facts.
//   The keyword parser in bot_orders.cpp is the fallback when the model is off or doesn't answer.
//

#include "bots.h"

#include "common/logging.h"
#include "common/settings.h"

#include "map/ability.h"
#include "map/ai/ai_container.h"
#include "map/entities/char_entity.h"
#include "map/party.h"
#include "map/spell.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <vector>

namespace bots
{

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

auto Json::size() const -> std::size_t
{
    const auto* array = std::get_if<Array>(&value);
    return array != nullptr ? array->size() : 0;
}

auto Json::str() const -> std::string
{
    const auto* text = std::get_if<std::string>(&value);
    return text != nullptr ? *text : std::string{};
}

auto Json::num() const -> double
{
    if (const auto* number = std::get_if<double>(&value))
    {
        return *number;
    }
    return 0.0;
}

auto llmEscape(const std::string& text) -> std::string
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

JsonReader::JsonReader(const std::string& text, const JsonDialect dialect)
: text_(text)
, dialect_(dialect)
{
}

auto JsonReader::read() -> std::optional<Json>
{
    auto value = parse(0);
    skipSpace();
    return value && at_ == text_.size() ? value : std::nullopt;
}

void JsonReader::skipSpace()
{
    while (at_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[at_])))
    {
        ++at_;
    }
}

auto JsonReader::parseString() -> std::optional<std::string>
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
            case 'b':
            case 'f':
                // Brain drops these. Pilot keeps the letter, the way its default arm did.
                if (dialect_ == JsonDialect::Brain)
                {
                    break;
                }
                out += text_[at_];
                break;
            case 'u':
            {
                if (at_ + 4 >= text_.size())
                {
                    return std::nullopt;
                }
                if (dialect_ == JsonDialect::Brain)
                {
                    // Only ASCII matters here: names, spells and keywords.
                    int               code  = 0;
                    const auto* const first = text_.data() + at_ + 1;
                    const auto [ptr, ec]    = std::from_chars(first, first + 4, code, 16);
                    if (ec != std::errc{} || ptr != first + 4)
                    {
                        return std::nullopt;
                    }
                    out += code < 0x80 ? static_cast<char>(code) : '?';
                }
                else
                {
                    out += '?';
                }
                at_ += 4;
                break;
            }
            default: out += text_[at_]; break;
        }
    }
    return std::nullopt;
}

auto JsonReader::parse(const int depth) -> std::optional<Json>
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
            // Both dialects skip space before the next key. The pilot copy did not, so a tool call written
            // as {"where": "X", "reason": "y"} failed and the decision was dropped.
            skipSpace();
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

    if (dialect_ == JsonDialect::Pilot)
    {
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
        const auto slice  = text_.substr(start, at_ - start);
        char*      end    = nullptr;
        const auto number = std::strtod(slice.c_str(), &end);
        if (end == slice.c_str())
        {
            return std::nullopt;
        }
        return Json{ number };
    }

    const auto start = at_;
    while (at_ < text_.size() && (std::isdigit(static_cast<unsigned char>(text_[at_])) || std::string_view("+-.eE").find(text_[at_]) != std::string_view::npos))
    {
        ++at_;
    }
    if (start == at_)
    {
        return std::nullopt;
    }
    return Json{ std::strtod(text_.substr(start, at_ - start).c_str(), nullptr) };
}


namespace
{

using xi::Job;

auto lowered(std::string text) -> std::string
{
    std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

struct ToolCall
{
    std::string name;
    Json        args;
};

struct Job_
{
    uint64      id{};
    std::string head; // the request up to the end of its messages
    std::string tail; // the tools and settings after them
};

// gpt-oss makes one call per answer: after a lone call it hears that's done and is asked again.
constexpr int              kMaxRounds = 3;
constexpr std::string_view kDone      = "Done. Call another tool only for something else the line asks for in so many words; otherwise call no_action.";

struct Result
{
    uint64                id{};
    bool                  answered{};
    std::vector<ToolCall> calls;
};

struct Shared
{
    std::mutex              mutex;
    std::condition_variable wake;
    std::deque<Job_>        jobs;
    std::vector<Result>     results;
};

// Never destroyed, like the chat worker's: the thread waits on it for the life of the process.
Shared& shared = *new Shared;

void worker()
{
    while (true)
    {
        Job_ job;
        {
            std::unique_lock lock(shared.mutex);
            shared.wake.wait(lock, [] { return !shared.jobs.empty(); });
            job = std::move(shared.jobs.front());
            shared.jobs.pop_front();
        }

        Result result{ .id = job.id };
        try
        {
            const auto                                       timeout  = std::max(5, settingOr<int32>("bots.LLM_TIMEOUT", 30));
            const auto                                       deadline = timer::now() + std::chrono::seconds(timeout);
            std::string                                      more; // later rounds: the calls so far and their results
            std::vector<std::pair<std::string, std::string>> seen; // name and arguments of each call
            for (int round = 0; round < kMaxRounds; ++round)
            {
                const auto left = std::chrono::duration_cast<std::chrono::seconds>(deadline - timer::now()).count();
                if (round > 0 && left < 3)
                {
                    break;
                }
                const auto reply = httpPost(llmUrl(), settingOr<std::string>("bots.LLM_API_KEY", std::string{}), job.head + more + job.tail,
                                            round == 0 ? timeout : static_cast<int32>(left));
                const auto json  = reply.status == 200 ? JsonReader(reply.body, JsonDialect::Brain).read() : std::nullopt;
                const auto* message = json && json->get("choices") && json->get("choices")->at(0) ? json->get("choices")->at(0)->get("message") : nullptr;
                if (message == nullptr)
                {
                    if (round == 0)
                    {
                        ShowWarningFmt("bots: the party brain got no usable answer (HTTP {}): {}", reply.status, reply.body.substr(0, 200));
                    }
                    break;
                }
                result.answered = true;

                const auto* calls = message->get("tool_calls");
                int         real     = 0;
                bool        repeated = false;
                for (std::size_t i = 0; calls != nullptr && i < calls->size(); ++i)
                {
                    const auto* function = calls->at(i)->get("function");
                    if (function == nullptr || function->get("name") == nullptr)
                    {
                        continue;
                    }
                    // Arguments come as a JSON string holding a JSON object.
                    const auto name = function->get("name")->str();
                    const auto text = function->get("arguments") ? function->get("arguments")->str() : std::string("{}");
                    if (round > 0 && (name == "no_action" || std::ranges::contains(seen, std::pair{ name, text })))
                    {
                        repeated = repeated || name != "no_action";
                        continue;
                    }
                    auto args = JsonReader(text.empty() ? std::string("{}") : text, JsonDialect::Brain).read();
                    result.calls.push_back(ToolCall{ name, args ? std::move(*args) : Json{ Json::Object{} } });
                    seen.emplace_back(name, text);
                    real += name != "no_action";
                }
                if (calls == nullptr || calls->size() != 1 || real != 1 || repeated)
                {
                    break;
                }

                const auto* call      = calls->at(0);
                const auto  id        = call->get("id") ? call->get("id")->str() : std::string("call_0");
                const auto  reasoning = message->get("reasoning_content") ? message->get("reasoning_content")->str() : std::string{};
                more += fmt::format(R"(,{{"role":"assistant","content":"","reasoning_content":"{}","tool_calls":[{{"id":"{}","type":"function","function":{{"name":"{}","arguments":"{}"}}}}]}})",
                                    llmEscape(reasoning), llmEscape(id), llmEscape(seen.back().first), llmEscape(seen.back().second));
                more += fmt::format(R"(,{{"role":"tool","tool_call_id":"{}","content":"{}"}})", llmEscape(id), kDone);
            }
        }
        catch (const std::exception& err)
        {
            // answered stays false so handleChat falls back to planOrder for this waiting entry.
            ShowErrorFmt("bots: party brain request failed: {}", err.what());
            result = Result{ .id = job.id };
        }
        catch (...)
        {
            ShowErrorFmt("bots: party brain request failed");
            result = Result{ .id = job.id };
        }

        std::lock_guard lock(shared.mutex);
        shared.results.push_back(std::move(result));
    }
}

// One worker for both askBrain and askHuntReply: they share shared.jobs.
std::once_flag workerStarted;

void ensureWorker()
{
    std::call_once(workerStarted, [] { std::thread(worker).detach(); });
}

struct Context
{
    std::string         text;
    std::string         speaker;
    std::vector<uint32> botIds;
    bool                hunt{}; // a Harem "want in?" tell, not a party order
};

// Main thread only: what each request was about.
std::map<uint64, Context> contexts;
uint64                    nextId = 1;

constexpr std::array<const char*, 23> kJobNames = {
    "",        "Warrior", "Monk",    "White Mage", "Black Mage", "Red Mage", "Thief",        "Paladin", "Dark Knight", "Beastmaster", "Bard",      "Ranger",
    "Samurai", "Ninja",   "Dragoon", "Summoner",   "Blue Mage",  "Corsair",  "Puppetmaster", "Dancer",  "Scholar",     "Geomancer",   "Rune Fencer",
};

auto jobName(const Job job) -> const char*
{
    const auto index = static_cast<std::size_t>(job);
    return index < kJobNames.size() ? kJobNames[index] : "adventurer";
}

// Spells a party might ask a bot for, listed for each bot that knows them. Nukes go in as the top tier per element.
constexpr std::array kAskable = {
    xi::Spell::Cure,         xi::Spell::CureIi,      xi::Spell::CureIii,      xi::Spell::CureIv,     xi::Spell::Curaga,       xi::Spell::CuragaIi,
    xi::Spell::Raise,        xi::Spell::RaiseIi,     xi::Spell::Reraise,       xi::Spell::Poisona,     xi::Spell::Paralyna,     xi::Spell::Blindna,
    xi::Spell::Silena,       xi::Spell::Stona,        xi::Spell::Viruna,        xi::Spell::Cursna,      xi::Spell::Erase,        xi::Spell::Protect,
    xi::Spell::ProtectIi,   xi::Spell::ProtectIii,  xi::Spell::Shell,         xi::Spell::ShellIi,    xi::Spell::ShellIii,    xi::Spell::Protectra,
    xi::Spell::Shellra,      xi::Spell::Haste,        xi::Spell::Refresh,       xi::Spell::Regen,       xi::Spell::RegenIi,     xi::Spell::Blink,
    xi::Spell::Stoneskin,    xi::Spell::Aquaveil,     xi::Spell::Phalanx,       xi::Spell::Sneak,       xi::Spell::Invisible,    xi::Spell::Deodorize,
    xi::Spell::Dia,          xi::Spell::DiaIi,       xi::Spell::DiaIii,       xi::Spell::Bio,         xi::Spell::BioIi,       xi::Spell::Slow,
    xi::Spell::SlowIi,      xi::Spell::Paralyze,     xi::Spell::ParalyzeIi,   xi::Spell::Silence,     xi::Spell::Blind,        xi::Spell::BlindIi,
    xi::Spell::Bind,         xi::Spell::Gravity,      xi::Spell::Sleep,         xi::Spell::SleepIi,    xi::Spell::Sleepga,      xi::Spell::Dispel,
    xi::Spell::FoeLullaby,  xi::Spell::HordeLullaby, xi::Spell::BattlefieldElegy, xi::Spell::CarnageElegy, xi::Spell::UtsusemiIchi, xi::Spell::UtsusemiNi,
};

constexpr std::array<std::array<xi::Spell, 3>, 6> kNukeFamilies = { {
    { xi::Spell::StoneIii, xi::Spell::StoneIi, xi::Spell::Stone },
    { xi::Spell::WaterIii, xi::Spell::WaterIi, xi::Spell::Water },
    { xi::Spell::AeroIii, xi::Spell::AeroIi, xi::Spell::Aero },
    { xi::Spell::FireIii, xi::Spell::FireIi, xi::Spell::Fire },
    { xi::Spell::BlizzardIii, xi::Spell::BlizzardIi, xi::Spell::Blizzard },
    { xi::Spell::ThunderIii, xi::Spell::ThunderIi, xi::Spell::Thunder },
} };

auto spellName(const xi::Spell id) -> std::string
{
    auto* PSpell = spell::GetSpell(id);
    return PSpell != nullptr ? prettyName(PSpell->getName()) : std::string{};
}

// "Cure II", "cure_ii", "cure 2" and the like, to a spell id.
auto findSpell(const std::string& name) -> std::optional<xi::Spell>
{
    static const auto byName = []
    {
        std::map<std::string, xi::Spell> names;
        for (uint16 id = 1; id < MAX_SPELL_ID; ++id)
        {
            if (auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(id)); PSpell != nullptr && PSpell->getSpellGroup() != xi::SpellGroup::Trust)
            {
                names.try_emplace(lowered(PSpell->getName()), static_cast<xi::Spell>(id));
            }
        }
        return names;
    }();

    std::string key;
    for (const char c : lowered(name))
    {
        if (c == ' ' || c == '-')
        {
            key += '_';
        }
        else if (c != '\'' && c != ':')
        {
            key += c;
        }
    }
    for (const auto& [digits, roman] : { std::pair{ "_4", "_iv" }, std::pair{ "_3", "_iii" }, std::pair{ "_2", "_ii" } })
    {
        if (key.ends_with(digits))
        {
            key = key.substr(0, key.size() - 2) + roman;
        }
    }
    const auto it = byName.find(key);
    return it != byName.end() ? std::optional(it->second) : std::nullopt;
}

// The asked-for spell and the lower tiers of it, best first: "Cure III" -> Cure III, Cure II, Cure.
auto ladderOf(const xi::Spell id) -> std::vector<xi::Spell>
{
    auto* PSpell = spell::GetSpell(id);
    if (PSpell == nullptr)
    {
        return {};
    }

    static constexpr std::array<std::string_view, 5> tiers = { "_v", "_iv", "_iii", "_ii", "" };

    auto base = lowered(PSpell->getName());
    for (const auto tier : tiers)
    {
        if (!tier.empty() && base.ends_with(tier))
        {
            base.resize(base.size() - tier.size());
            break;
        }
    }

    std::vector<xi::Spell> ladder;
    bool                 reached = false;
    for (const auto tier : tiers)
    {
        const auto next = findSpell(base + std::string(tier));
        reached         = reached || (next && *next == id);
        if (reached && next)
        {
            ladder.push_back(*next);
        }
    }
    return ladder.empty() ? std::vector<xi::Spell>{ id } : ladder;
}

auto canCast(CCharEntity* PChar, const std::vector<xi::Spell>& ladder) -> bool
{
    return std::ranges::any_of(ladder, [&](const xi::Spell id) { return raiseCastable(PChar, id); });
}

auto canProvoke(CCharEntity* PChar) -> bool
{
    return charutils::hasAbility(PChar, ABILITY_PROVOKE) || spell::CanUseSpell(PChar, xi::Spell::Flash);
}

// Healers first for help, red mages first for enfeebles, tanks first for hate.
auto castPreference(const Job job, const bool onMonster) -> int
{
    if (onMonster)
    {
        return job == Job::RDM ? 0 : job == Job::WHM ? 1 : job == Job::BLM ? 2 : job == Job::BRD ? 3 : 4;
    }
    return job == Job::WHM ? 0 : job == Job::RDM ? 1 : job == Job::SCH ? 2 : job == Job::PLD ? 3 : 4;
}

auto tankPreference(const Job job) -> int
{
    return job == Job::PLD ? 0 : job == Job::WAR ? 1 : job == Job::NIN || job == Job::RUN ? 2 : 3;
}

auto fightingName(CCharEntity* PSpeaker) -> std::string
{
    auto* PTarget = PSpeaker->GetBattleTarget();
    for (auto* PMember : withTrusts(PSpeaker))
    {
        if (PTarget == nullptr && PMember->PAI->IsEngaged())
        {
            PTarget = PMember->GetBattleTarget();
        }
    }
    return PTarget != nullptr && !PTarget->isDead() ? prettyName(PTarget->getName()) : std::string("nothing");
}

auto roster(CCharEntity* PSpeaker, const std::vector<Bot*>& bots) -> std::string
{
    std::string out = "Party (leader first):\n";
    auto members = withTrusts(PSpeaker);
    std::ranges::stable_partition(members, [&](const CBattleEntity* PMember) { return PMember == PSpeaker->PParty->GetLeader(); });

    for (auto* PMember : members)
    {
        const bool isBot = std::ranges::any_of(bots, [&](const Bot* bot) { return bot->charId == PMember->id; });
        const auto* kind = isBot ? "bot" : PMember->objtype == TYPE_TRUST ? "trust (fights on its own, takes no orders)" : "real player";
        std::string also;
        if (isBot)
        {
            if (const auto* PJobs = dynamic_cast<CCharEntity*>(PMember))
            {
                also = otherLevelledJobs(PJobs);
            }
        }
        out += fmt::format("- {}: {}, {} {}{}{}.", memberName(PMember), kind, jobName(PMember->GetMJob()), PMember->GetMLevel(),
                           also.empty() ? std::string{} : ", " + also, PMember == PSpeaker->PParty->GetLeader() ? ", the leader" : "");
        out += PMember->isDead() ? " Dead." : fmt::format(" HP {}%{}.", PMember->GetHPP(), PMember->GetMaxMP() > 0 ? fmt::format(", MP {}%", PMember->GetMPP()) : "");

        if (isBot)
        {
            if (const auto found = std::ranges::find_if(bots, [&](const Bot* one) { return one != nullptr && one->charId == PMember->id; });
                found != bots.end() && (*found)->citizen)
            {
                if (const auto note = citizenVisitNote(**found); !note.empty())
                {
                    out += " " + note;
                }
            }
        }

        if (auto* PChar = dynamic_cast<CCharEntity*>(PMember); isBot && PChar != nullptr)
        {
            std::vector<std::string> can{ "can pull" };
            if (canProvoke(PChar))
            {
                can.emplace_back("can Provoke");
            }
            out += " " + fmt::format("{}", fmt::join(can, ", ")) + ".";

            std::vector<std::string> spells;
            for (const auto id : kAskable)
            {
                if (raiseCastable(PChar, id))
                {
                    spells.push_back(spellName(id));
                }
            }
            for (const auto& family : kNukeFamilies)
            {
                if (const auto best = std::ranges::find_if(family, [&](const xi::Spell id) { return spell::CanUseSpell(PChar, id); }); best != family.end())
                {
                    spells.push_back(spellName(*best));
                }
            }
            if (!spells.empty())
            {
                out += fmt::format(" Spells: {}.", fmt::join(spells, ", "));
            }

            // Songs, rolls and avatars with what they do, so a request by effect ("accuracy song") finds them.
            std::vector<std::string> songs;
            for (const auto* kind : { "march", "minuet", "madrigal", "ballad", "paeon", "minne", "mambo", "prelude" })
            {
                const auto ladder = songLadder(kind);
                if (const auto best = std::ranges::find_if(ladder, [&](const xi::Spell id) { return spell::CanUseSpell(PChar, id); }); best != ladder.end())
                {
                    songs.push_back(fmt::format("{} ({})", spellName(*best), songDoes(*best)));
                }
            }
            if (!songs.empty())
            {
                out += fmt::format(" Songs: {}.", fmt::join(songs, ", "));
            }

            std::vector<std::string> rolls;
            for (uint16 id = ABILITY_FIGHTERS_ROLL; id <= ABILITY_TACTICIANS_ROLL; ++id)
            {
                if (charutils::hasAbility(PChar, id))
                {
                    rolls.push_back(fmt::format("{} ({})", prettyName(ability::GetAbility(id)->getName()), rollDoes(id)));
                }
            }
            if (!rolls.empty())
            {
                out += fmt::format(" Rolls: {}.", fmt::join(rolls, ", "));
            }

            std::vector<std::string> avatars;
            for (const auto id : { xi::Spell::Carbuncle, xi::Spell::Fenrir, xi::Spell::Ifrit, xi::Spell::Titan, xi::Spell::Leviathan, xi::Spell::Garuda, xi::Spell::Shiva,
                                   xi::Spell::Ramuh, xi::Spell::Diabolos })
            {
                if (spell::CanUseSpell(PChar, id))
                {
                    avatars.push_back(spellName(id));
                }
            }
            if (!avatars.empty())
            {
                out += fmt::format(" Avatars: {}.", fmt::join(avatars, ", "));
            }

            if (const auto bot = std::ranges::find(bots, PMember->id, &Bot::charId); bot != bots.end())
            {
                out += describeDirectives(**bot);
            }
        }
        out += "\n";
    }

    const auto camp   = campSpot(PSpeaker);
    const auto choice = pullChoiceText(PSpeaker);
    out += fmt::format("Now: {}. {}.{} Fighting: {}.", PSpeaker->loc.zone ? prettyName(PSpeaker->loc.zone->getName()) : std::string("somewhere"),
                       camp ? "Camp is set" : "No camp set", choice.empty() ? "" : " " + choice, fightingName(PSpeaker));
    if (const auto* PTank = mainTank(PSpeaker); PTank != nullptr)
    {
        out += fmt::format(" Main tank: {}.", memberName(PTank));
    }
    return out;
}

constexpr std::string_view kRules =
    "You coordinate the bots in a Final Fantasy XI party. A party member just said something in party chat.\n"
    "Call exactly the tools that carry out what they asked for, or no_action.\n"
    "- Only a request or instruction gets actions. Small talk, thanks, jokes, complaints, praise (\"nice pull\") and questions\n"
    "  (\"who can raise?\") get no_action; the bots will answer those in chat.\n"
    "  \"come here\", \"come to me\", \"coming here\", and \"follow me\" are a follow even as a question\n"
    "  (\"are you coming here?\"): party_order follow for the bot named in the line, or everyone.\n"
    "  \"where are you\" asks where a bot is: no_action, the bot answers with its location. It is not a follow.\n"
    "- One bot per job, unless the line is meant for everyone (\"everyone rest\", \"let's go\").\n"
    "- A bot named in the line gets the job if it can do it; otherwise the best bot in the roster.\n"
    "- Use only spells and abilities the roster lists for that bot.\n"
    "- Buffs and cures go on party members: \"everyone\" only when they say so, otherwise the one who spoke (\"need heals\",\n"
    "  \"cure me\"). \"That\", \"it\" or \"the add\" means a monster. Abilities like Provoke are never cast as spells.\n"
    "- Saying how they are or what they're doing is not a request: \"brb\", \"afk\", \"out of mp\", \"tired\", \"lol\". When in\n"
    "  doubt, no_action.\n"
    "- FFXI shorthand: voke = Provoke, rr = Raise, sn/inv = Sneak and Invisible, pro/shell = Protect/Shell, para = Paralyze,\n"
    "  inc = a monster is coming, add/link = an extra monster, >> points at a target, / between jobs is main/sub,\n"
    "  hold (here) = stay, move out = follow, pulling hate = getting the monster's attention.\n"
    "- cast is one cast, now. keep_up is from now on (\"keep slow on it\", \"keep haste on me\"): buffs kept on someone,\n"
    "  enfeebles kept on the monster, a bard's songs (always keep_up), a corsair's rolls, a summoner's avatar. Songs and rolls\n"
    "  go by what they do.\n"
    "- stop_using and resume for \"don't nuke\", \"no more sleep\", \"you can ws again\"; reset_instructions for \"back to normal\";\n"
    "  set_tank when they say who tanks.\n"
    "- A line that asks for several things (\"pro and shell\", \"stop pulling, Aldric you pull\") gets a call for each.\n"
    "- \"only\", \"pull\", \"pull only\", \"just\", \"hunt ... for camp\" and \"we hunt\" plus a monster name what to pull.\n"
    "  They are not assign_puller. \"X, you pull\" and \"you're pulling\" are assign_puller.\n"
    "- \"kill\" or \"attack\" plus a monster, while the party is fighting or that monster is already on the party,\n"
    "  is party_order attack. It is not a pull list and not assign_puller.\n"
    "- \"who will pull\" and \"who's pulling\" are questions: no_action.\n"
    "- A line that is only auto-translate phrases and includes Raise (\"{ Raise } { Can I have it? }\") is a raise\n"
    "  request: no_action. Do not cast it.\n"
    "- A whole kind (\"no more songs\", \"don't nuke\") is one stop_using call naming the kind, not one per spell.\n"
    "- A summoner keeps an avatar out with keep_up (\"keep Garuda out\"); \"release\" or \"dismiss\" the avatar is stop_using pets.\n"
    "- Earlier chat is context; act on the latest line. A correction (\"no, I want X\") replaces what was asked before it.\n\n";

auto tools(const std::vector<std::string>& botNames, const std::vector<std::string>& memberNames) -> std::string
{
    const auto quoted = [](const std::vector<std::string>& names)
    {
        std::vector<std::string> out;
        for (const auto& name : names)
        {
            out.push_back(fmt::format("\"{}\"", llmEscape(name)));
        }
        return fmt::format("{}", fmt::join(out, ","));
    };
    const auto bot     = fmt::format(R"({{"type":"string","enum":[{}]}})", quoted(botNames));
    auto       targets = memberNames;
    targets.emplace_back("everyone");
    targets.emplace_back("monster");
    auto keepTargets = targets;
    keepTargets.emplace_back("melee");
    keepTargets.emplace_back("mages");
    auto everyBot = botNames;
    everyBot.emplace_back("everyone");
    const auto anyBot = fmt::format(R"({{"type":"string","enum":[{}]}})", quoted(everyBot));

    const auto tool = [](const std::string_view name, const std::string_view description, const std::string& properties, const std::string& required)
    {
        return fmt::format(R"({{"type":"function","function":{{"name":"{}","description":"{}","parameters":{{"type":"object","properties":{{{}}},"required":[{}]}}}}}})",
                           name, description, properties, required);
    };

    std::vector<std::string> all = {
        tool("no_action", "Nothing to do: the line isn't a request or instruction.", "", ""),
        tool("set_camp", "Make the leader's current spot the camp: the party stays there and fights monsters brought to it.", "", ""),
        tool("break_camp", "The party leaves camp and follows the leader again.", "", ""),
        tool("assign_puller", "This bot starts pulling monsters back to camp. Not a line that names a monster to hunt, pull or kill.", fmt::format(R"("bot":{})", bot), R"("bot")"),
        tool("stop_pulling", "Nobody pulls any more, or pulls pause.", "", ""),
        tool("cast", "A bot casts a spell.",
             fmt::format(R"("bot":{},"spell":{{"type":"string"}},"target":{{"type":"string","enum":[{}]}})", bot, quoted(targets)), R"("bot","spell","target")"),
        tool("provoke", "A bot provokes the monster.", fmt::format(R"("bot":{})", bot), R"("bot")"),
        tool("party_order", "An instruction for several bots at once.",
             fmt::format(R"("order":{{"type":"string","enum":["attack","stop_attacking","rest","stay","follow","assist"]}},"bots":{{"type":"array","items":{},"description":"empty means everyone"}})", bot),
             R"("order","bots")"),
        tool("keep_up", "A bot keeps something going from now on: a buff on party members, an enfeeble on the monster, bard songs, corsair rolls, or a summoner's avatar.",
             fmt::format(R"("bot":{},"what":{{"type":"string","description":"a spell, song, roll or avatar from the roster"}},"target":{{"type":"string","enum":[{}]}})", bot,
                         quoted(keepTargets)),
             R"("bot","what","target")"),
        tool("stop_using", "Bots stop using something until told they can again: nukes, weapon skills, enfeebles, sleep, songs, pets, provoke, ranged attacks, job abilities, two-hours, buffs, or one spell or ability.",
             fmt::format(R"("bot":{},"what":{{"type":"string"}})", anyBot), R"("bot","what")"),
        tool("resume", "Bots may use again something they were told to stop using.", fmt::format(R"("bot":{},"what":{{"type":"string"}})", anyBot), R"("bot","what")"),
        tool("reset_instructions", "Bots drop everything they were told to keep up or stop using and play their own way again.", fmt::format(R"("bot":{})", anyBot),
             R"("bot")"),
        tool("set_tank", R"(Only when they say who tanks (\"I'll tank\", \"Aldric, you tank\"): that member is the party's main tank from now on.)",
             fmt::format(R"("member":{{"type":"string","enum":[{}]}})", quoted(memberNames)), R"("member")"),
    };
    return fmt::format("[{}]", fmt::join(all, ","));
}

auto findBot(const std::vector<Bot*>& bots, const std::string& name) -> Bot*
{
    const auto it = std::ranges::find_if(bots, [&](const Bot* bot) { return lowered(bot->name) == lowered(name); });
    return it != bots.end() ? *it : nullptr;
}

auto doing(const std::string& what) -> std::string
{
    return fmt::format("You were just asked to {} and you're doing it now.", what);
}

// Why nobody, or this bot, can cast it, in facts the model can repeat.
auto cantCast(CCharEntity* PChar, const xi::Spell id) -> std::string
{
    auto*       PSpell = spell::GetSpell(id);
    const auto  name   = spellName(id);
    const auto  level  = PSpell != nullptr ? PSpell->getJob(PChar->GetMJob()) : 255;
    if (level == 0 || level == 255)
    {
        return fmt::format("You were just asked to cast {}, but nobody in the party can: a {} never gets it. Don't claim anything about other jobs.", name,
                           jobName(PChar->GetMJob()));
    }
    if (level > PChar->GetMLevel())
    {
        return fmt::format("You were just asked to cast {}, but nobody in the party can yet: {}s get it at level {} and you're level {}.", name,
                           jobName(PChar->GetMJob()), level, PChar->GetMLevel());
    }
    if (raiseUnlearned(PChar, id))
    {
        return fmt::format("You were just asked to cast {}, but nobody in the party can: you never learned that spell.", name);
    }
    return fmt::format("You were just asked to cast {}, but you can't right now (not enough MP, or it's still recharging).", name);
}

auto findAbility(const std::string& name) -> std::optional<uint16>
{
    static const auto byName = []
    {
        std::map<std::string, uint16> names;
        for (uint16 id = 1; id < MAX_ABILITY_ID; ++id)
        {
            if (auto* PAbility = ability::GetAbility(id))
            {
                names.try_emplace(familyName(PAbility->getName()), id);
            }
        }
        return names;
    }();
    const auto it = byName.find(familyName(name));
    return it != byName.end() ? std::optional(it->second) : std::nullopt;
}

// What the model named: spells best first (a song's lower tiers included), or an ability.
struct Wanted
{
    std::vector<xi::Spell> ladder;
    uint16               ability{};
};

// "Haste", "Cure III", "Chaos Roll", "Garuda", "Sword Madrigal (accuracy)", "madrigal" or "accuracy song".
auto resolve(std::string said) -> std::optional<Wanted>
{
    said = said.substr(0, said.find('('));
    while (!said.empty() && std::isspace(static_cast<unsigned char>(said.back())))
    {
        said.pop_back();
    }
    if (said.empty())
    {
        return std::nullopt;
    }

    if (const auto spell = findSpell(said))
    {
        // A song by name: it and the weaker ones of its kind, in case the bard hasn't learnt it yet.
        if (songDoes(*spell) != nullptr)
        {
            auto ladder = songLadder(spellName(*spell));
            ladder.erase(ladder.begin(), std::ranges::find(ladder, *spell));
            return Wanted{ .ladder = ladder };
        }
        return Wanted{ .ladder = ladderOf(*spell) };
    }
    if (const auto ability = findAbility(said))
    {
        return Wanted{ .ability = *ability };
    }
    if (auto ladder = songLadder(said); !ladder.empty())
    {
        return Wanted{ .ladder = ladder };
    }
    return std::nullopt;
}

auto canDo(CCharEntity* PChar, const Wanted& wanted) -> bool
{
    return wanted.ability != 0 ? knowsAbility(PChar, wanted.ability) : canCast(PChar, wanted.ladder);
}

// The name to say: the tier this bot will actually use.
auto nameFor(CCharEntity* PChar, const Wanted& wanted) -> std::string
{
    if (wanted.ability != 0)
    {
        return prettyName(ability::GetAbility(wanted.ability)->getName());
    }
    const auto known = std::ranges::find_if(wanted.ladder, [&](const xi::Spell id) { return raiseCastable(PChar, id); });
    return spellName(known != wanted.ladder.end() ? *known : wanted.ladder.front());
}

// Whom a standing instruction covers: rolls everyone, avatars the summoner, enfeebles the monster, songs the asker's side
// (melee or mages) unless a side or everyone was named, self-only spells the caster, other buffs whoever was named.
auto keepFor(const Wanted& wanted, const std::string& target, CCharEntity* PSpeaker) -> std::pair<KeepFor, uint32>
{
    const auto* PSpell = wanted.ladder.empty() ? nullptr : spell::GetSpell(wanted.ladder.front());
    const auto  named  = lowered(target);
    if (PSpell == nullptr)
    {
        return { KeepFor::Everyone, 0 };
    }
    if (PSpell->getSpellGroup() == xi::SpellGroup::Summoning)
    {
        return { KeepFor::Self, 0 };
    }
    if ((PSpell->getValidTarget() & xi::TargetType::Enemy) != xi::TargetType::None)
    {
        return { KeepFor::Monster, 0 };
    }

    CBattleEntity* PMember = PSpeaker;
    for (auto* POther : withTrusts(PSpeaker))
    {
        if (namedAs(POther, named))
        {
            PMember = POther;
        }
    }
    if (named == "melee" || named == "mages" || named == "everyone")
    {
        return { named == "melee" ? KeepFor::Melee : named == "mages" ? KeepFor::Mages : KeepFor::Everyone, 0 };
    }
    if (songDoes(wanted.ladder.front()) != nullptr)
    {
        const auto job = PMember->GetMJob();
        const bool mage = job == Job::WHM || job == Job::BLM || job == Job::RDM || job == Job::BRD || job == Job::SMN || job == Job::SCH || job == Job::GEO;
        return { mage ? KeepFor::Mages : KeepFor::Melee, 0 };
    }
    if ((PSpell->getValidTarget() & (xi::TargetType::PlayerParty | xi::TargetType::PlayerPartyPianissimo)) == xi::TargetType::None)
    {
        return { KeepFor::Self, 0 };
    }
    return { KeepFor::Member, PMember->id };
}

auto whomText(const KeepFor who, const uint32 memberId, const Bot& bot) -> std::string
{
    switch (who)
    {
        case KeepFor::Self: return "yourself";
        case KeepFor::Member:
        {
            if (memberId == bot.charId)
            {
                return "yourself";
            }
            if (const auto* PMember = zoneutils::GetChar(memberId); PMember != nullptr)
            {
                return PMember->getName();
            }
            if (const auto* PChar = zoneutils::GetChar(bot.charId); PChar != nullptr)
            {
                for (const auto* PMember : withTrusts(PChar))
                {
                    if (PMember->id == memberId)
                    {
                        return memberName(PMember);
                    }
                }
            }
            return "them";
        }
        case KeepFor::Melee: return "the melee";
        case KeepFor::Mages: return "the mages";
        case KeepFor::Everyone: return "everyone";
        case KeepFor::Monster: return "the monster";
    }
    return {};
}

// Same thing to keep: one song kind, one spell family, one ability.
auto sameKind(const KeepUp& keep, const Wanted& wanted) -> bool
{
    if (keep.ability != 0 || wanted.ability != 0)
    {
        return keep.ability == wanted.ability;
    }
    const auto kind = [](const xi::Spell id) { return songDoes(id) != nullptr ? spellName(songLadder(spellName(id)).front()) : familyName(spellName(id)); };
    return !keep.ladder.empty() && !wanted.ladder.empty() && kind(keep.ladder.front()) == kind(wanted.ladder.front());
}

// Sets the instruction on the bot and says what it now does, in facts the model can repeat.
auto keepUp(Bot& bot, const Wanted& wanted, const KeepFor who, const uint32 memberId) -> std::string
{
    auto*      PChar = bot.entity();
    auto&      told  = directivesOf(bot);
    const auto name  = nameFor(PChar, wanted);

    std::erase_if(told.keep, [&](const KeepUp& keep) { return sameKind(keep, wanted) && keep.who == who && keep.memberId == memberId; });
    told.keep.insert(told.keep.begin(), KeepUp{ .ladder = wanted.ladder, .ability = wanted.ability, .who = who, .memberId = memberId, .name = name });

    // A bard holds only so many songs on each person: the oldest request for the same people goes.
    const bool song = !wanted.ladder.empty() && songDoes(wanted.ladder.front()) != nullptr;
    if (song)
    {
        int asked = 0;
        std::erase_if(told.keep,
                      [&](const KeepUp& keep)
                      {
                          const bool same = !keep.ladder.empty() && songDoes(keep.ladder.front()) != nullptr && keep.who == who && keep.memberId == memberId;
                          return same && ++asked > songsHeldBy(PChar);
                      });
        if (told.restraints & kNoSongs)
        {
            told.restraints &= ~kNoSongs;
        }
    }

    std::string note;
    if (!wanted.ladder.empty() && spellName(wanted.ladder.front()) != name)
    {
        note = fmt::format("You don't have {} yet, so it's {}. ", spellName(wanted.ladder.front()), name);
    }
    if (wanted.ability != 0)
    {
        note += fmt::format("You were just asked to keep up {} ({}) and from now on you do.", name, rollDoes(wanted.ability) ? rollDoes(wanted.ability) : "as asked");
    }
    else if (song)
    {
        note += fmt::format("You were just asked to sing {} ({}) for {} and from now on you keep it going.", name, songDoes(wanted.ladder.front()),
                            whomText(who, memberId, bot));
    }
    else if (who == KeepFor::Self && spell::GetSpell(wanted.ladder.front())->getSpellGroup() == xi::SpellGroup::Summoning)
    {
        note += fmt::format("You were just asked to keep {} out and from now on you do, between fights too.", name);
    }
    else
    {
        note += fmt::format("You were just asked to keep {} on {} and from now on you do.", name, whomText(who, memberId, bot));
    }
    return note + describeDirectives(bot);
}

// Turns the model's calls into checked orders for bots in the party.
auto plansFor(const std::vector<ToolCall>& calls, const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& bots) -> std::vector<OrderPlan>
{
    // "{ Raise } { Can I have it? }" is a raise request. A cast here lands on the wrong target.
    if (autoTranslateRaise(text))
    {
        ShowInfoFmt("bots: the party brain saw a raise request on \"{}\"; not a cast", text);
        return {};
    }

    std::vector<OrderPlan> plans;
    const auto order = [&](const OrderKind kind) { return Order{ .kind = kind, .speakerId = PSpeaker->id, .expires = timer::now() + std::chrono::seconds(20) }; };
    const auto everyone = [&](const OrderKind kind, const std::string& what, const std::vector<Bot*>& who)
    {
        for (std::size_t i = 0; i < who.size(); ++i)
        {
            plans.push_back(OrderPlan{ .bot = who[i], .order = order(kind), .note = doing(what), .quiet = i > 0 });
        }
    };

    for (const auto& call : calls)
    {
        const auto arg = [&](const char* key) { return call.args.get(key) ? call.args.get(key)->str() : std::string{}; };

        if (call.name == "set_camp" && !bots.empty())
        {
            plans.push_back(OrderPlan{ .bot = bots.front(), .order = order(OrderKind::Camp), .note = "The party just set up camp here, and you're staying put." });
        }
        else if (call.name == "break_camp")
        {
            // The model took "you're standing still in the camp!" for this; the camp goes only when the line says to leave it.
            // "this way", "change camp" and "zone line" do. A map grid, a bare question, or a place name alone does not.
            if (!saysPhrase(lowered(text), { "break", "breaking", "leave", "leaving", "move", "moving", "pack up", "packing up", "let's go", "lets go", "follow me",
                                             "new camp", "relocate", "head out", "heading out", "move on", "moving on", "done here", "camp elsewhere",
                                             "change camp", "move camp", "switch camp", "this way", "over here", "over there", "come on", "come here",
                                             "let's move", "lets move", "go somewhere else", "somewhere else", "find a better spot", "better spot", "zone line" }))
            {
                ShowInfoFmt("bots: the party brain wanted camp broken on \"{}\", which doesn't say to", text);
                continue;
            }
            const auto first = plans.size();
            everyone(OrderKind::Follow, "leave camp and follow the leader", bots);
            for (auto i = first; i < plans.size(); ++i)
            {
                plans[i].order->subject = PSpeaker->PParty->GetLeader() != nullptr ? PSpeaker->PParty->GetLeader()->id : 0;
            }
        }
        else if (call.name == "stop_pulling" && !bots.empty())
        {
            // The model also calls it for "bats only" and "I said pull beetles"; pulling stops only when the line says so.
            if (!saysPhrase(lowered(text), { "stop", "pause", "hold", "wait", "enough", "quit", "no more", "don't pull", "dont pull", "do not pull", "i'll pull",
                                             "ill pull", "i will pull", "i pull", "let me pull", "break" }))
            {
                ShowInfoFmt("bots: the party brain wanted pulls stopped on \"{}\", which doesn't say to", text);
                continue;
            }
            plans.push_back(OrderPlan{ .bot = bots.front(), .order = order(OrderKind::StopPull), .note = "The party just stopped having a bot pull." });
        }
        else if (call.name == "assign_puller")
        {
            // "hunt lizards" names what to pull. "Kost, you pull" names who.
            const auto said = lowered(text);
            if (saysPhrase(said, { "hunt", "hunting", "kill", "killing" }) &&
                !saysPhrase(said, { "you pull", "you're pulling", "youre pulling", "you're the puller", "youre the puller" }))
            {
                ShowInfoFmt("bots: the party brain wanted a puller on \"{}\", which names what to pull", text);
                continue;
            }
            // The model takes "you keep pulling hate" for pulls; a line whose only pulling is hate gets no puller.
            auto pulls = lowered(text);
            for (const std::string_view hate : { "pulling hate", "pulls hate", "pull hate", "pulled hate", "pulling aggro", "pull aggro", "pulling the hate" })
            {
                for (auto at = pulls.find(hate); at != std::string::npos; at = pulls.find(hate))
                {
                    pulls.erase(at, hate.size());
                }
            }
            if (pulls != lowered(text) && !saysPhrase(pulls, { "pull", "pulls", "pulling", "puller" }))
            {
                ShowInfoFmt("bots: the party brain wanted a puller on \"{}\", which is about hate", text);
                continue;
            }
            if (auto* bot = findBot(bots, arg("bot")); bot != nullptr)
            {
                plans.push_back(OrderPlan{ .bot = bot, .order = order(OrderKind::Pull), .note = doing("pull monsters back to camp for the party") });
            }
        }
        else if (call.name == "provoke")
        {
            auto* bot = findBot(bots, arg("bot"));
            if (bot == nullptr || !canProvoke(bot->entity()))
            {
                std::vector<Bot*> able;
                std::ranges::copy_if(bots, std::back_inserter(able), [](Bot* other) { return canProvoke(other->entity()); });
                std::ranges::stable_sort(able, [](Bot* a, Bot* b) { return tankPreference(a->entity()->GetMJob()) < tankPreference(b->entity()->GetMJob()); });
                bot = able.empty() ? nullptr : able.front();
            }
            if (bot != nullptr)
            {
                plans.push_back(OrderPlan{ .bot = bot, .order = order(OrderKind::Provoke), .note = doing("provoke the monster") });
            }
        }
        else if (call.name == "party_order")
        {
            static const std::map<std::string, std::pair<OrderKind, const char*>> kinds = {
                { "attack", { OrderKind::Attack, "attack the monster" } }, { "stop_attacking", { OrderKind::Stop, "stop attacking" } },
                { "rest", { OrderKind::Rest, "rest" } },                   { "stay", { OrderKind::Stay, "stay where you are" } },
                { "follow", { OrderKind::Follow, "follow" } },             { "assist", { OrderKind::Assist, "assist" } },
            };
            const auto kind = kinds.find(arg("order"));
            if (kind == kinds.end())
            {
                continue;
            }
            std::vector<Bot*> who;
            if (const auto* list = call.args.get("bots"))
            {
                for (std::size_t i = 0; i < list->size(); ++i)
                {
                    if (auto* bot = findBot(bots, list->at(i)->str()); bot != nullptr)
                    {
                        who.push_back(bot);
                    }
                }
            }
            // Follow and assist: whom is read from the line (the parser gets it right more often than the model), and isn't among the bots told to.
            CBattleEntity* PSubject = nullptr;
            std::string    what     = kind->second.second;
            if (kind->second.first == OrderKind::Follow || kind->second.first == OrderKind::Assist)
            {
                PSubject = orderSubject(text, kind->second.first, PSpeaker);
                what     = fmt::format("{} {}", what, PSubject == PSpeaker ? "them" : PSubject->getName());
            }
            const auto others = [&](const std::vector<Bot*>& from)
            {
                std::vector<Bot*> out;
                std::ranges::copy_if(from, std::back_inserter(out), [&](const Bot* bot) { return PSubject == nullptr || bot->charId != PSubject->id; });
                return out;
            };
            auto doers = others(who);
            if (doers.empty())
            {
                doers = others(bots);
            }
            const auto first = plans.size();
            everyone(kind->second.first, what, doers);
            for (auto i = first; i < plans.size(); ++i)
            {
                plans[i].order->subject = PSubject != nullptr ? PSubject->id : 0;
            }
        }
        else if (call.name == "cast" || call.name == "keep_up")
        {
            // What was named: unknown gets an honest answer instead of a made-up one.
            const auto said   = arg(call.name == "cast" ? "spell" : "what");
            const auto wanted = resolve(said);
            auto*      named  = findBot(bots, arg("bot"));
            if (!wanted)
            {
                ShowInfoFmt("bots: the party brain named something unknown: {}", said);
                if (auto* answer = named != nullptr ? named : bots.empty() ? nullptr : bots.front())
                {
                    plans.push_back(OrderPlan{ .bot = answer,
                                               .note = fmt::format("You were just asked for \"{}\", which isn't a spell, song or ability you know. Say you're not sure "
                                                                   "what they mean, and don't claim to be doing anything.",
                                                                   said) });
                }
                continue;
            }

            const auto* PFirst    = wanted->ladder.empty() ? nullptr : spell::GetSpell(wanted->ladder.front());
            const auto  target    = lowered(arg("target"));
            const bool  onMonster = target == "monster" || (PFirst != nullptr && (PFirst->getValidTarget() & xi::TargetType::Enemy) != xi::TargetType::None);

            // The named bot if it can, else the best one that can, else the reason nobody can.
            auto* bot = named;
            if (bot == nullptr || !canDo(bot->entity(), *wanted))
            {
                std::vector<Bot*> able;
                std::ranges::copy_if(bots, std::back_inserter(able), [&](Bot* other) { return canDo(other->entity(), *wanted); });
                std::ranges::stable_sort(able, [&](Bot* a, Bot* b) {
                    return castPreference(a->entity()->GetMJob(), onMonster) < castPreference(b->entity()->GetMJob(), onMonster);
                });
                if (able.empty())
                {
                    auto* answer = bot != nullptr ? bot : bots.empty() ? nullptr : bots.front();
                    if (answer != nullptr)
                    {
                        plans.push_back(OrderPlan{ .bot = answer,
                                                   .note = wanted->ability != 0
                                                               ? fmt::format("You were just asked to use {}, but nobody in the party can.", nameFor(answer->entity(), *wanted))
                                                               : cantCast(answer->entity(), wanted->ladder.front()) });
                    }
                    continue;
                }
                bot = able.front();
            }

            // Any other ability is used once: Barrage, Release, Benediction.
            if (wanted->ability != 0 && rollDoes(wanted->ability) == nullptr)
            {
                auto use    = order(OrderKind::Ability);
                use.ability = wanted->ability;
                plans.push_back(OrderPlan{ .bot = bot, .order = use, .note = doing(fmt::format("use {}", nameFor(bot->entity(), *wanted))) });
                continue;
            }

            // Songs, rolls and avatars are always kept up; anything else is when asked to and its effect can be watched.
            const bool always = wanted->ability != 0 || (PFirst != nullptr && (songDoes(wanted->ladder.front()) != nullptr || PFirst->getSpellGroup() == xi::SpellGroup::Summoning));
            if (always || (call.name == "keep_up" && canKeepUp(wanted->ladder.front())))
            {
                const auto [who, memberId] = keepFor(*wanted, arg("target"), PSpeaker);
                plans.push_back(OrderPlan{ .bot = bot, .note = keepUp(*bot, *wanted, who, memberId) });
                continue;
            }

            const auto& ladder = wanted->ladder;
            const auto  spell  = std::optional(ladder.front());

            std::vector<uint32> targets;
            if (target == "everyone")
            {
                for (const auto* PMember : withTrusts(PSpeaker))
                {
                    targets.push_back(PMember->id);
                }
            }
            else if (!onMonster)
            {
                const auto members = withTrusts(PSpeaker);
                const auto member  = std::ranges::find_if(members, [&](const CBattleEntity* PMember) { return namedAs(PMember, target); });
                targets.push_back(member != members.end() ? (*member)->id : PSpeaker->id);
            }

            auto cast    = order(OrderKind::Cast);
            cast.spells  = ladder;
            cast.targets = targets;
            plans.push_back(OrderPlan{ .bot = bot, .order = cast,
                                       .note = doing(fmt::format("cast {}{}", spellName(*spell), onMonster ? " on the monster" : "")) +
                                               (call.name == "keep_up" ? " It's a single cast: you can't tell when it wears off, so they'll need to ask again." : "") });
        }
        else if (call.name == "stop_using" || call.name == "resume")
        {
            const bool stop   = call.name == "stop_using";
            const auto what   = arg("what");
            const auto flag   = restraintFor(what);
            const auto wanted = flag == 0 ? resolve(what) : std::nullopt;

            std::vector<Bot*> who = bots;
            if (auto* one = findBot(bots, arg("bot")); one != nullptr)
            {
                who = { one };
            }
            if (who.empty())
            {
                continue;
            }
            if (flag == 0 && !wanted)
            {
                plans.push_back(OrderPlan{ .bot = who.front(),
                                           .note = fmt::format("You were just told about \"{}\", which isn't something you use. Say you're not sure what they mean.", what) });
                continue;
            }

            const auto family = !wanted ? std::string{} : wanted->ability != 0 ? familyName(ability::GetAbility(wanted->ability)->getName())
                                                                               : familyName(spellName(wanted->ladder.front()));
            const auto label  = !wanted ? what : nameFor(who.front()->entity(), *wanted);

            // What a category covers among the things kept up, so "no songs" also drops the songs asked for.
            const auto inCategory = [&](const KeepUp& keep)
            {
                const auto* PSpell = keep.ladder.empty() ? nullptr : spell::GetSpell(keep.ladder.front());
                const bool  song   = PSpell != nullptr && songDoes(keep.ladder.front()) != nullptr;
                const bool  avatar = PSpell != nullptr && PSpell->getSpellGroup() == xi::SpellGroup::Summoning;
                return ((flag & kNoSongs) && song) || ((flag & (kNoEnfeebles | kNoSleeps)) && keep.who == KeepFor::Monster) || ((flag & kNoPets) && avatar) ||
                       ((flag & kNoBuffs) && !song && !avatar && keep.who != KeepFor::Monster);
            };

            for (std::size_t i = 0; i < who.size(); ++i)
            {
                auto& told = directivesOf(*who[i]);
                if (flag != 0)
                {
                    told.restraints = stop ? (told.restraints | flag) : (told.restraints & ~flag);
                    if (stop)
                    {
                        std::erase_if(told.keep, inCategory);
                    }
                }
                else if (stop)
                {
                    if (!std::ranges::contains(told.avoid, family))
                    {
                        told.avoid.push_back(family);
                    }
                    std::erase_if(told.keep, [&](const KeepUp& keep) { return sameKind(keep, *wanted); });
                }
                else
                {
                    std::erase(told.avoid, family);
                }
                plans.push_back(OrderPlan{ .bot   = who[i],
                                           .note  = stop ? fmt::format("You were just told to stop using {}; from now on you don't, until told you can again.", label)
                                                         : fmt::format("You were just told you can use {} again.", label),
                                           .quiet = i > 0 });
            }
        }
        else if (call.name == "reset_instructions")
        {
            std::vector<Bot*> who = bots;
            if (auto* one = findBot(bots, arg("bot")); one != nullptr)
            {
                who = { one };
            }
            for (std::size_t i = 0; i < who.size(); ++i)
            {
                auto& told = directivesOf(*who[i]);
                told       = Directives{ .partyId = told.partyId };
                plans.push_back(OrderPlan{ .bot   = who[i],
                                           .note  = "You were just told to go back to your own judgment: everything you were asked to keep up or stop doing is dropped.",
                                           .quiet = i > 0 });
            }
        }
        else if (call.name == "set_tank" && !bots.empty())
        {
            // "You're the leader", "X leads", "X is leader" are not who tanks. A tank word in the same line still is.
            // This module has no packet that hands the party lead to a named member, so this plan is only dropped.
            const auto said = lowered(text);
            if (saysPhrase(said, { "leader", "lead", "leads", "leading" }) && !saysPhrase(said, { "tank", "tanks", "tanking", "tanker", "mt" }))
            {
                ShowInfoFmt("bots: the party brain wanted a tank set on \"{}\", which is about the leader", text);
                continue;
            }
            CBattleEntity* PTank = PSpeaker;
            for (auto* PMember : withTrusts(PSpeaker))
            {
                if (namedAs(PMember, arg("member")))
                {
                    PTank = PMember;
                }
            }
            // Already the tank: most likely a question ("who's tanking?"), so it's only answered.
            if (const auto* PNow = mainTank(PSpeaker); PNow == PTank)
            {
                plans.push_back(OrderPlan{ .bot = bots.front(), .note = fmt::format("{} is the party's main tank.", memberName(PTank)) });
                continue;
            }
            setMainTank(PSpeaker->PParty->GetPartyID(), PTank->id);

            const auto tanker = std::ranges::find(bots, PTank->id, &Bot::charId);
            plans.push_back(tanker != bots.end()
                                ? OrderPlan{ .bot = *tanker, .note = "You were just made the party's main tank: you hold hate, and the others leave it to you." }
                                : OrderPlan{ .bot = bots.front(), .note = fmt::format("{} is the party's main tank now; the bots leave hate to them.", memberName(PTank)) });
        }
    }
    return plans;
}


// The model field both ask paths put in front of "messages". Empty when LLM_MODEL is empty.
auto modelPrefix() -> std::string
{
    if (const auto name = settingOr<std::string>("bots.LLM_MODEL", std::string{}); !name.empty())
    {
        return fmt::format(R"("model":"{}",)", llmEscape(name));
    }
    return {};
}

// head is the request through the user message. tail is the tools and the token cap after it.
auto brainParts(const std::string& model, const std::string& system, const std::string& user, const std::string& toolJson) -> std::pair<std::string, std::string>
{
    const auto head = fmt::format(R"({{{}"messages":[{{"role":"system","content":"{}"}},{{"role":"user","content":"{}"}})", model, llmEscape(system), llmEscape(user));
    const auto tail = fmt::format(R"(],"tools":{},"tool_choice":"required","max_tokens":{},"temperature":0}})", toolJson,
                                  300 + std::max(0, settingOr<int32>("bots.LLM_THINK_TOKENS", 0)));
    return { head, tail };
}

auto enqueue(std::string head, std::string tail, Context context) -> uint64
{
    const auto id = nextId++;
    contexts[id]  = std::move(context);
    std::lock_guard lock(shared.mutex);
    shared.jobs.push_back(Job_{ id, std::move(head), std::move(tail) });
    shared.wake.notify_one();
    return id;
}

} // namespace

auto askBrain(const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& bots) -> uint64
{
    if (!settingOr<bool>("bots.LLM_ORDERS", false) || PSpeaker == nullptr || PSpeaker->PParty == nullptr || bots.empty())
    {
        return 0;
    }
    // Test server 2026-11-24: a blank party line still cost a model call ("party brain on \"  \"").
    if (std::ranges::all_of(text, [](const unsigned char c) { return std::isspace(c) != 0; }))
    {
        return 0;
    }

    ensureWorker();

    std::vector<std::string> botNames;
    std::vector<uint32>      botIds;
    for (const auto* bot : bots)
    {
        botNames.push_back(bot->name);
        botIds.push_back(bot->charId);
    }
    std::vector<std::string> memberNames;
    for (const auto* PMember : withTrusts(PSpeaker))
    {
        memberNames.push_back(memberName(PMember));
    }

    const auto model = modelPrefix();

    // The party's last few lines before this one, so a follow-up or a correction reads in context.
    auto       earlier = partyChat(PSpeaker->PParty->GetPartyID());
    const auto line    = fmt::format("{}: {}", PSpeaker->getName(), text);
    if (!earlier.empty() && earlier.back() == line)
    {
        earlier.pop_back();
    }
    if (earlier.size() > 8)
    {
        earlier.erase(earlier.begin(), earlier.end() - 8);
    }
    const auto said = earlier.empty() ? line : fmt::format("Earlier party chat, for context:\n{}\n\nThe line to act on:\n{}", fmt::join(earlier, "\n"), line);

    const auto system = fmt::format("{}{}", kRules, roster(PSpeaker, bots));
    auto [head, tail] = brainParts(model, system, said, tools(botNames, memberNames));
    return enqueue(std::move(head), std::move(tail), Context{ text, PSpeaker->getName(), botIds });
}

void askHuntReply(const std::string& from, const std::string& text)
{
    if (!settingOr<bool>("bots.LLM_ORDERS", false) || from.empty())
    {
        return;
    }
    if (std::ranges::all_of(text, [](const unsigned char c) { return std::isspace(c) != 0; }))
    {
        return;
    }

    ensureWorker();

    const auto model = modelPrefix();

    const auto system =
        "A hunt leader asked this player whether they want in on one notorious monster. "
        "Call hunt_yes if they want to come. Call hunt_no if they do not. Call no_action if it is unclear. Do not give party orders.";
    const auto tools = R"([{"type":"function","function":{"name":"hunt_yes","description":"The player wants in on the hunt.","parameters":{"type":"object","properties":{},"required":[]}}},{"type":"function","function":{"name":"hunt_no","description":"The player does not want in.","parameters":{"type":"object","properties":{},"required":[]}}},{"type":"function","function":{"name":"no_action","description":"The reply is not a yes or a no.","parameters":{"type":"object","properties":{},"required":[]}}}])";
    auto [head, tail] = brainParts(model, system, text, tools);
    enqueue(std::move(head), std::move(tail), Context{ text, from, {}, true });
}

auto brainOutcomes(std::vector<Bot>& online) -> std::vector<BrainOutcome>
{
    std::vector<Result> done;
    {
        std::lock_guard lock(shared.mutex);
        done.swap(shared.results);
    }

    std::vector<BrainOutcome> outcomes;
    for (auto& result : done)
    {
        const auto context = contexts.find(result.id);
        if (context == contexts.end())
        {
            continue;
        }

        if (context->second.hunt)
        {
            bool yes = false;
            bool no  = false;
            if (result.answered)
            {
                for (const auto& call : result.calls)
                {
                    yes = yes || call.name == "hunt_yes";
                    no  = no || call.name == "hunt_no";
                }
            }
            const char* which = yes && !no ? "hunt_yes" : no ? "hunt_no" : "no_action";
            ShowInfoFmt("bots: party brain on \"{}\": {}", context->second.text, which);
            if (yes || no)
            {
                haremJudge(context->second.speaker, yes && !no);
            }
            contexts.erase(context);
            continue;
        }

        BrainOutcome outcome{ .id = result.id, .answered = result.answered };
        auto*        PSpeaker = zoneutils::GetCharByName(context->second.speaker);
        if (result.answered && PSpeaker != nullptr && PSpeaker->PParty != nullptr)
        {
            // Bots that left the party or logged out since the line was said drop out.
            std::vector<Bot*> bots;
            for (const auto id : context->second.botIds)
            {
                if (const auto bot = std::ranges::find(online, id, &Bot::charId);
                    bot != online.end() && bot->entity() != nullptr && bot->entity()->PParty == PSpeaker->PParty)
                {
                    bots.push_back(&*bot);
                }
            }

            std::vector<std::string> names;
            for (const auto& call : result.calls)
            {
                names.push_back(call.name);
            }
            outcome.plans = plansFor(result.calls, context->second.text, PSpeaker, bots);
            ShowInfoFmt("bots: party brain on \"{}\": {} -> {} job(s)", context->second.text, fmt::join(names, ", "), outcome.plans.size());
        }
        contexts.erase(context);
        outcomes.push_back(std::move(outcome));
    }
    return outcomes;
}

} // namespace bots
