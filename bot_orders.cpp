//
// Party requests in chat ("provoke that", "protect please", "cure Ysolde", "stop", "stay here").
//
//   Plain word matching, not the model: the model would agree to anything. The bot
//   that takes the request is told in its chat prompt, so its reply matches what it does.
//

#include "bots.h"

#include "map/ability.h"
#include "map/entities/char_entity.h"
#include "map/party.h"
#include "map/spell.h"
#include "map/utils/charutils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>

namespace bots
{

// "{ Raise } { Can I have it? } (F-8)": the whole line is auto-translate phrases, plus an optional map
// position. One of the phrases is Raise. That is a raise request, not a spell cast on whoever is named.
auto autoTranslateRaise(const std::string& text) -> bool
{
    bool raise = false;
    bool saw   = false;
    for (std::size_t i = 0; i < text.size();)
    {
        const auto c = static_cast<unsigned char>(text[i]);
        if (std::isspace(c) != 0)
        {
            ++i;
            continue;
        }
        if (text[i] == '{')
        {
            const auto end = text.find('}', i + 1);
            if (end == std::string::npos)
            {
                return false;
            }
            auto phrase = lowerCase(text.substr(i + 1, end - (i + 1)));
            while (!phrase.empty() && std::isspace(static_cast<unsigned char>(phrase.front())) != 0)
            {
                phrase.erase(phrase.begin());
            }
            while (!phrase.empty() && std::isspace(static_cast<unsigned char>(phrase.back())) != 0)
            {
                phrase.pop_back();
            }
            saw = true;
            if (phrase == "raise" || phrase == "raise ii" || phrase == "raise iii" || phrase == "arise")
            {
                raise = true;
            }
            i = end + 1;
            continue;
        }
        if (text[i] == '(')
        {
            const auto end = text.find(')', i + 1);
            if (end == std::string::npos)
            {
                return false;
            }
            bool letter = false;
            bool digit  = false;
            bool pos    = true;
            for (const char p : text.substr(i + 1, end - (i + 1)))
            {
                const auto u = static_cast<unsigned char>(p);
                if (std::isalpha(u) != 0)
                {
                    letter = true;
                }
                else if (std::isdigit(u) != 0)
                {
                    digit = true;
                }
                else if (p != '-' && std::isspace(u) == 0)
                {
                    pos = false;
                }
            }
            if (!pos || !letter || !digit)
            {
                return false;
            }
            i = end + 1;
            continue;
        }
        return false;
    }
    return raise && saw;
}

namespace
{

using xi::Job;

auto lowered(std::string text) -> std::string
{
    std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// Whole-word (or whole-phrase) match.
auto says(const std::string& text, const std::string_view phrase) -> bool
{
    for (auto at = text.find(phrase); at != std::string::npos; at = text.find(phrase, at + 1))
    {
        const bool startOk = at == 0 || !std::isalpha(static_cast<unsigned char>(text[at - 1]));
        const auto end     = at + phrase.size();
        const bool endOk   = end >= text.size() || !std::isalpha(static_cast<unsigned char>(text[end]));
        if (startOk && endOk)
        {
            return true;
        }
    }
    return false;
}

auto saysAny(const std::string& text, const std::initializer_list<std::string_view> phrases) -> bool
{
    return std::ranges::any_of(phrases, [&](const std::string_view phrase) { return says(text, phrase); });
}

// "don't follow", "dont come", "do not stay": the word after the negation is not the order.
auto negatedPhrase(const std::string& text, const std::string_view action) -> bool
{
    return says(text, fmt::format("don't {}", action)) || says(text, fmt::format("dont {}", action)) || says(text, fmt::format("do not {}", action));
}

// A follow the speaker took back: "don't follow", "don't come". Narrower than bots.h followLineNegated,
// which also refuses any line with "not" or "stop" in it ("don't stop, come here" is still a follow).
auto orderFollowNegated(const std::string& text) -> bool
{
    return negatedPhrase(text, "follow") || negatedPhrase(text, "come");
}

// "where are you from" and its short forms: small talk, not a follow and not a place question.
auto orderWhereFrom(const std::string& text) -> bool
{
    return says(text, "where are you from") || says(text, "where're you from") || says(text, "where you from") || whereAreYouFrom(text);
}

auto stayLineNegated(const std::string& text) -> bool
{
    return negatedPhrase(text, "stay") || negatedPhrase(text, "wait");
}

// "don't stop" is not a stop. "stop" alone, and "don't attack", still are.
auto stopLineNegated(const std::string& text) -> bool
{
    return negatedPhrase(text, "stop");
}

struct KillLine
{
    bool hit{};
    bool needsName{}; // a party bot's name led the sentence: only that bot. "kill it" does not need a name.
};

// Words that may sit in front of the order and still leave it an order. "go killing" is the exception: "go" is the verb there.
// "plz", "hey", "let", "you", "can", "could", "would", "will", "somebody", and "someone" are the polite forms
// ("can you kill that", "plz kill it"). "you got the kill" is still chat: "got" is not the verb.
auto orderFiller(const std::string_view word) -> bool
{
    return word == "please" || word == "pls" || word == "plz" || word == "ok" || word == "okay" || word == "now" || word == "just" ||
           word == "go" || word == "lets" || word == "let" || word == "hey" || word == "you" || word == "can" || word == "could" ||
           word == "would" || word == "will" || word == "somebody" || word == "someone" || word == "everyone" || word == "guys" ||
           word == "all";
}

auto apostropheLen(const std::string& text, const std::size_t i) -> std::size_t
{
    if (i >= text.size())
    {
        return 0;
    }
    if (text[i] == '\'')
    {
        return 1;
    }
    // U+2019, the curly apostrophe in "let’s" and "we’re".
    if (i + 2 < text.size() && static_cast<unsigned char>(text[i]) == 0xE2 && static_cast<unsigned char>(text[i + 1]) == 0x80 &&
        static_cast<unsigned char>(text[i + 2]) == 0x99)
    {
        return 3;
    }
    return 0;
}

// "let's" and "we're" stay one word. A split would leave "s" and "re", which are not fillers.
auto dropInteriorApostrophes(const std::string& text) -> std::string
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();)
    {
        const auto n      = apostropheLen(text, i);
        const bool inside = n != 0 && i > 0 && i + n < text.size() && std::isalpha(static_cast<unsigned char>(text[i - 1])) != 0 &&
                            std::isalpha(static_cast<unsigned char>(text[i + n])) != 0;
        if (inside)
        {
            i += n;
            continue;
        }
        if (n != 0)
        {
            out.append(text, i, n);
            i += n;
            continue;
        }
        out.push_back(text[i]);
        ++i;
    }
    return out;
}

// A party bot, already lowered. Unknown words are not names: "nice kill" is chat, "Krok kill that" is an order.
auto namedBot(const std::string_view word, const std::vector<std::string>* names) -> bool
{
    return names != nullptr && std::ranges::any_of(*names, [&](const std::string& name) { return name == word; });
}

// "don't" / "dont" / "do not" / "no" / "stop" / "never" / "can't" / "cannot", on the apostrophe-normalised sentence.
// "can't" is "cant" once the apostrophe is dropped, so "can't kill that" is not an order.
auto sentenceNegated(const std::vector<std::string_view>& words) -> bool
{
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (words[i] == "dont" || words[i] == "no" || words[i] == "stop" || words[i] == "never" || words[i] == "cant" || words[i] == "cannot")
        {
            return true;
        }
        if (words[i] == "do" && i + 1 < words.size() && words[i + 1] == "not")
        {
            return true;
        }
    }
    return false;
}

// "start killing", "keep killing", "go killing". "go kill" is the filler plus "kill", not this.
auto killingVerb(const std::vector<std::string_view>& words, const std::size_t i) -> bool
{
    return i + 1 < words.size() && (words[i] == "start" || words[i] == "keep" || words[i] == "go") && words[i + 1] == "killing";
}

// Nothing after the verb is an order. So is an object. "kill time" and "kill later" are not. "kill the" with no noun is not.
// "start killing it" and "go killing time" are not: that object is "it", "time", or "later".
// "time" or "later" anywhere after the verb is the same refusal: "kill it later", "attack the crab later".
// Trailing fillers stay ("kill it now").
auto deadTarget(const std::string_view word) -> bool
{
    return word == "time" || word == "later";
}

auto objectAllowed(const std::vector<std::string_view>& words, std::size_t i, const bool killing) -> bool
{
    auto end = words.size();
    while (end > i && orderFiller(words[end - 1]))
    {
        --end;
    }
    if (i >= end)
    {
        return true;
    }
    if (words[i] == "the" || words[i] == "a")
    {
        ++i;
        if (i >= end)
        {
            return false;
        }
    }
    if (killing && (words[i] == "it" || deadTarget(words[i])))
    {
        return false;
    }
    if (deadTarget(words[i]))
    {
        return false;
    }
    for (std::size_t j = i + 1; j < end; ++j)
    {
        if (deadTarget(words[j]))
        {
            return false;
        }
    }
    return true;
}

// One sentence. ". , ! ? ; :" and a newline already split it. A leading bot name is a filler, and only that bot is told.
auto sentenceAttack(const std::vector<std::string_view>& words, const std::vector<std::string>* names) -> KillLine
{
    if (words.empty() || sentenceNegated(words))
    {
        return {};
    }
    std::size_t i = 0;
    while (i < words.size() && orderFiller(words[i]) && !killingVerb(words, i))
    {
        ++i;
    }
    bool needsName = false;
    if (i < words.size() && namedBot(words[i], names) && words[i] != "kill" && words[i] != "attack" && !killingVerb(words, i))
    {
        needsName = true;
        ++i;
        while (i < words.size() && orderFiller(words[i]) && !killingVerb(words, i))
        {
            ++i;
        }
    }
    if (i >= words.size())
    {
        return {};
    }
    if (words[i] == "kill" || words[i] == "attack")
    {
        if (!objectAllowed(words, i + 1, false))
        {
            return {};
        }
        return KillLine{ true, needsName };
    }
    if (killingVerb(words, i) && objectAllowed(words, i + 2, true))
    {
        return KillLine{ true, needsName };
    }
    return {};
}

// "kill" or "attack" as the first non-filler word of a sentence, or "start/keep/go killing".
// Everything else that merely contains the word ("nice kill", "Krok got the kill", "we're killing it") is chat.
// A sentence that is only a party bot's name is a vocative: "Krok, kill that" tells Krok, "Krok, nice kill" is chat.
auto attackLine(const std::string& raw, const std::vector<std::string>* names) -> KillLine
{
    const auto text = dropInteriorApostrophes(raw);
    std::vector<std::string_view> words;
    bool                          carryName = false;
    const auto take = [&]() -> KillLine
    {
        if (words.size() == 1 && namedBot(words[0], names) && words[0] != "kill" && words[0] != "attack")
        {
            carryName = true;
            words.clear();
            return {};
        }
        auto hit = sentenceAttack(words, names);
        if (hit.hit && carryName)
        {
            hit.needsName = true;
        }
        // The vocative applies to the next sentence only. "Krok, nice. kill" is the whole party.
        carryName = false;
        words.clear();
        return hit;
    };
    for (std::size_t at = 0; at < text.size();)
    {
        const auto c = static_cast<unsigned char>(text[at]);
        if (text[at] == '.' || text[at] == ',' || text[at] == '!' || text[at] == '?' || text[at] == ';' || text[at] == ':' || text[at] == '\n' ||
            text[at] == '\r')
        {
            if (const auto hit = take(); hit.hit)
            {
                return hit;
            }
            ++at;
            continue;
        }
        if (std::isalpha(c) == 0)
        {
            ++at;
            continue;
        }
        const auto start = at;
        while (at < text.size() && std::isalpha(static_cast<unsigned char>(text[at])) != 0)
        {
            ++at;
        }
        words.emplace_back(std::string_view(text).substr(start, at - start));
    }
    return take();
}

struct Request
{
    OrderKind            kind{};
    std::vector<SpellID> spells;
    bool                 onMonster{};
    const char*          what{};
    bool                 needsName{}; // only when a bot is named in the line
};

auto parse(const std::string& text, const std::vector<std::string>* names = nullptr) -> std::optional<Request>
{
    // "{ Raise } ..." is a raise call, handled before this parser. Matching "raise" here cast it on the speaker.
    if (autoTranslateRaise(text))
    {
        return std::nullopt;
    }

    const auto t = lowered(text);

    // Checked in order: "heal me" is a cure, "heal up" is a rest.
    if (saysAny(t, { "provoke", "voke", "grab hate", "get hate", "take hate", "pull hate" }))
    {
        return Request{ OrderKind::Provoke, {}, true, "provoke the monster" };
    }
    if (saysAny(t, { "stop pulling", "no more pulls", "dont pull", "don't pull", "i'll pull", "ill pull", "i will pull", "i pull", "let me pull" }))
    {
        return Request{ OrderKind::StopPull, {}, false, "stop pulling" };
    }
    // "who's pulling" and "who will pull" are answered in chat (the current puller, or a volunteer). They are not a new assignment.
    if (saysAny(t, { "start pulling", "pull for us", "you pull", "somebody pull", "someone pull", "anybody pull", "anyone pull", "need a puller",
                     "who can pull", "can you pull", "could you pull", "will you pull", "please pull", "pull please",
                     "go pull", "be the puller", "you're the puller", "youre the puller", "be puller", "pull plz", "pull pls", "you're pulling", "youre pulling" }))
    {
        return Request{ OrderKind::Pull, {}, false, "pull monsters back to camp for the party" };
    }
    // A bare "pull" only counts with a bot's name in the line ("Kakaru pull"), or "nice pull" would hand out the job.
    if (says(t, "pull"))
    {
        return Request{ OrderKind::Pull, {}, false, "pull monsters back to camp for the party", true };
    }
    if (saysAny(t, { "camp here", "set camp", "new camp", "camp is here", "camping here", "this is camp", "make camp", "here's camp", "heres camp",
                     "we camp here", "lets camp", "let's camp" }))
    {
        return Request{ OrderKind::Camp, {}, false, "treat this spot as camp" };
    }
    if (saysAny(t, { "raise", "raise me", "rr" }))
    {
        return Request{ OrderKind::Cast, { SpellID::Raise_II, SpellID::Raise }, false, "cast Raise" };
    }
    if (saysAny(t, { "cure", "cures", "heal me", "heals", "need heals", "curing" }))
    {
        return Request{ OrderKind::Cast, { SpellID::Cure_IV, SpellID::Cure_III, SpellID::Cure_II, SpellID::Cure }, false, "cast Cure" };
    }
    if (saysAny(t, { "protect", "pro", "protectra" }))
    {
        return Request{ OrderKind::Cast, { SpellID::Protect_III, SpellID::Protect_II, SpellID::Protect }, false, "cast Protect" };
    }
    if (saysAny(t, { "shell", "shellra" }))
    {
        return Request{ OrderKind::Cast, { SpellID::Shell_III, SpellID::Shell_II, SpellID::Shell }, false, "cast Shell" };
    }
    if (says(t, "haste"))
    {
        return Request{ OrderKind::Cast, { SpellID::Haste }, false, "cast Haste" };
    }
    if (says(t, "refresh"))
    {
        return Request{ OrderKind::Cast, { SpellID::Refresh }, false, "cast Refresh" };
    }
    if (says(t, "regen"))
    {
        return Request{ OrderKind::Cast, { SpellID::Regen }, false, "cast Regen" };
    }
    if (says(t, "dia"))
    {
        return Request{ OrderKind::Cast, { SpellID::Dia_II, SpellID::Dia }, true, "cast Dia on the monster" };
    }
    if (says(t, "slow"))
    {
        return Request{ OrderKind::Cast, { SpellID::Slow }, true, "cast Slow on the monster" };
    }
    if (saysAny(t, { "paralyze", "para" }))
    {
        return Request{ OrderKind::Cast, { SpellID::Paralyze }, true, "cast Paralyze on the monster" };
    }
    if (says(t, "silence"))
    {
        return Request{ OrderKind::Cast, { SpellID::Silence }, true, "cast Silence on the monster" };
    }
    if (says(t, "bind"))
    {
        return Request{ OrderKind::Cast, { SpellID::Bind }, true, "cast Bind on the monster" };
    }
    if (says(t, "sleep"))
    {
        return Request{ OrderKind::Cast, { SpellID::Sleep }, true, "cast Sleep on the monster" };
    }
    if (saysAny(t, { "blind", "blindness" }))
    {
        return Request{ OrderKind::Cast, { SpellID::Blind }, true, "cast Blind on the monster" };
    }
    if (saysAny(t, { "nuke", "nuke it", "burn it" }))
    {
        return Request{ OrderKind::Cast,
                        { SpellID::Thunder_II, SpellID::Blizzard_II, SpellID::Fire_II, SpellID::Aero_II, SpellID::Stone_II, SpellID::Water_II,
                          SpellID::Thunder, SpellID::Blizzard, SpellID::Fire, SpellID::Aero, SpellID::Stone, SpellID::Water },
                        true, "nuke the monster" };
    }
    if (says(t, "assist"))
    {
        return Request{ OrderKind::Assist, {}, false, "assist" };
    }
    // Before Attack and Charm: "don't attack", "don't engage" and "don't charm" contain those words. "stop" alone still stops.
    // "don't stop" does not: the bare word "stop" sits inside it.
    if (!stopLineNegated(t) && saysAny(t, { "stop", "back off", "disengage", "hold off", "dont attack", "don't attack", "do not attack", "dont engage",
                                            "don't engage", "do not engage", "dont charm", "don't charm", "do not charm" }))
    {
        return Request{ OrderKind::Stop, {}, false, "stop attacking" };
    }
    if (says(t, "charm"))
    {
        return Request{ OrderKind::Charm, {}, true, "charm the monster" };
    }
    // "help me" is an attack. "help with ..." is not: that request belongs to the help-call path.
    // "kill" or "attack" has to lead the sentence. "engage" and "get it" stay whole-line orders.
    // "nice kill", "we're killing it", "kill time", and "don't kill" are chat. "stop" is still a stop, above.
    const auto killed = attackLine(t, names);
    const bool helpMe = says(t, "help me") && !says(t, "help with");
    const bool engage = saysAny(t, { "engage", "get it" });
    if (killed.hit)
    {
        return Request{ OrderKind::Attack, {}, true, "attack the monster", killed.needsName };
    }
    if (helpMe || engage)
    {
        return Request{ OrderKind::Attack, {}, true, "attack the monster", false };
    }
    if (saysAny(t, { "rest", "heal up", "/heal", "take a break" }))
    {
        return Request{ OrderKind::Rest, {}, false, "rest" };
    }
    if (!stayLineNegated(t) && saysAny(t, { "stay", "wait here", "hold position", "stay here" }))
    {
        return Request{ OrderKind::Stay, {}, false, "stay where you are" };
    }
    // Before "let's go": "lets go camp" contains that phrase, and that one is a camp, not a follow.
    if (isHeadOutLine(t))
    {
        return Request{ OrderKind::HeadOut, {}, false, "head out to a camp" };
    }
    // "don't follow me" and "where are you from" are not a follow. "where are you" is a question, not a follow
    // (PX1, PA-14). "come here" and "follow me" still are.
    if (!orderFollowNegated(t) && !orderWhereFrom(t) &&
        saysAny(t, { "follow", "follow me", "come here", "come to me", "coming here", "lets go", "let's go", "come on" }))
    {
        return Request{ OrderKind::Follow, {}, false, "follow" };
    }
    return std::nullopt;
}

auto canCastAny(CCharEntity* PChar, const std::vector<SpellID>& spells) -> bool
{
    return std::ranges::any_of(spells,
                               [&](const SpellID id)
                               {
                                   return spell::CanUseSpell(PChar, id);
                               });
}

auto canProvoke(CCharEntity* PChar) -> bool
{
    return charutils::hasAbility(PChar, ABILITY_PROVOKE) || spell::CanUseSpell(PChar, SpellID::Flash);
}

constexpr uint8 kNever      = 255;
constexpr uint8 kElegyLevel = 39; // Battlefield Elegy

constexpr std::array<const char*, 23> jobNames = {
    "",         "Warrior", "Monk",   "White Mage", "Black Mage", "Red Mage", "Thief",        "Paladin", "Dark Knight", "Beastmaster", "Bard",       "Ranger",
    "Samurai",  "Ninja",   "Dragoon", "Summoner",  "Blue Mage",  "Corsair",  "Puppetmaster", "Dancer",  "Scholar",     "Geomancer",   "Rune Fencer",
};

// The level this job first gets what was asked for, or kNever.
auto learnLevel(const Job job, const Request& request) -> uint8
{
    if (request.kind == OrderKind::Charm)
    {
        return job == Job::BST ? static_cast<uint8>(1) : kNever;
    }
    if (request.kind == OrderKind::Provoke)
    {
        auto* PProvoke = ability::GetAbility(ABILITY_PROVOKE);
        uint8 level    = PProvoke && PProvoke->getJob() == job ? PProvoke->getLevel() : kNever;
        if (auto* PFlash = spell::GetSpell(SpellID::Flash); PFlash && PFlash->getJob(job) != 255)
        {
            level = std::min(level, PFlash->getJob(job));
        }
        return level;
    }

    uint8 level = kNever;
    for (const auto id : request.spells)
    {
        if (auto* PSpell = spell::GetSpell(id); PSpell && PSpell->getJob(job) != 255 && PSpell->getJob(job) > 0)
        {
            level = std::min(level, PSpell->getJob(job));
        }
    }
    return level;
}

// Why the bot can't, in plain facts it can repeat.
auto cantNote(CCharEntity* PChar, const Request& request) -> std::string
{
    const auto job     = PChar->GetMJob();
    const auto name    = static_cast<std::size_t>(job) < jobNames.size() ? jobNames[static_cast<std::size_t>(job)] : "adventurer";
    const auto learned = learnLevel(job, request);

    if (learned == kNever)
    {
        return fmt::format("You were just asked to {}, but you can't: a {} never gets that. Don't claim anything about what other jobs can do.", request.what, name);
    }
    if (learned > PChar->GetMLevel())
    {
        return fmt::format("You were just asked to {}, but you can't yet: {}s get it at level {} and you're level {}.", request.what, name, learned,
                           PChar->GetMLevel());
    }
    return fmt::format("You were just asked to {}, but you can't right now (not enough MP, or it's still recharging).", request.what);
}

// Healers first for cures and buffs, tanks first for hate.
// Pullers: a bard with Elegy (it pulls from range, slows the monster and sleeps links), then NIN, THF, RNG or COR, tanks.
auto preference(const Job job, const uint8 level, const OrderKind kind) -> int
{
    if (kind == OrderKind::Pull)
    {
        switch (job)
        {
            case Job::BRD: return level >= kElegyLevel ? 0 : 5;
            case Job::NIN: return 1;
            case Job::THF: return 2;
            case Job::RNG:
            case Job::COR: return 3;
            case Job::PLD:
            case Job::WAR: return 4;
            default: return 5;
        }
    }
    if (kind == OrderKind::Charm)
    {
        return job == Job::BST ? 0 : 5;
    }
    if (kind == OrderKind::Provoke)
    {
        return job == Job::PLD ? 0 : job == Job::WAR ? 1 : job == Job::NIN || job == Job::RUN ? 2 : 3;
    }
    return job == Job::WHM ? 0 : job == Job::RDM ? 1 : job == Job::SCH ? 2 : 3;
}

} // namespace

// A real player telling the party to leave for a camp. "let's go" stays Follow.
auto isHeadOutLine(const std::string& text) -> bool
{
    const auto t = lowered(text);
    if (saysAny(t, { "head out", "lets head out", "let's head out", "go to camp", "lets go camp", "let's go camp" }))
    {
        return true;
    }
    // "ready" only as the whole line ("ready", "I'm ready!"), so "not ready yet" doesn't send the party.
    std::string letters;
    for (const char c : t)
    {
        if (std::isalpha(static_cast<unsigned char>(c)))
        {
            letters += c;
        }
    }
    return letters == "ready" || letters == "imready" || letters == "wereready" || letters == "readytogo";
}

// A player accepting a move the leader already offered. "let's go camp" stays a head-out line.
auto isMoveOnLine(const std::string& text) -> bool
{
    if (isHeadOutLine(text))
    {
        return false;
    }
    const auto t = lowered(text);
    if (saysPhrase(t, { "don't", "dont", "stop" }))
    {
        return false;
    }
    return saysPhrase(t, { "let's go", "lets go", "move" });
}

// "follow Ysolde", "assist Kakaru": the party member named after the keyword, else the speaker.
auto orderSubject(const std::string& text, const OrderKind kind, CCharEntity* PSpeaker) -> CBattleEntity*
{
    const auto        lower   = lowered(text);
    const std::string keyword = kind == OrderKind::Assist ? "assist" : "follow";
    const auto        at      = PSpeaker->PParty != nullptr ? lower.find(keyword) : std::string::npos;
    if (at == std::string::npos)
    {
        return PSpeaker;
    }

    CBattleEntity* PSubject = PSpeaker;
    std::size_t    nearest  = std::string::npos;
    for (auto* PMember : PSpeaker->PParty->members)
    {
        const auto found = lower.find(lowered(PMember->getName()), at + keyword.size());
        if (found != std::string::npos && found < nearest)
        {
            PSubject = PMember;
            nearest  = found;
        }
    }
    return PSubject;
}

// Lower is a better puller.
auto pullerRank(const Job job, const uint8 level) -> int
{
    return preference(job, level, OrderKind::Pull);
}

auto planOrder(const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& bots) -> std::vector<OrderPlan>
{
    if (PSpeaker == nullptr || PSpeaker->PParty == nullptr)
    {
        return {};
    }
    // Names the attack rule may treat as a leading filler. "Krok kill that" is an order; "nice kill" is not.
    std::vector<std::string> names;
    for (auto* bot : bots)
    {
        auto* PChar = bot->entity();
        if (PChar == nullptr || PChar->PParty != PSpeaker->PParty)
        {
            continue;
        }
        names.push_back(lowered(bot->name));
    }
    const auto request = parse(text, &names);
    if (!request)
    {
        return {};
    }
    // Bots say "ready" to each other. Only a real player sends the party to a camp.
    if (request->kind == OrderKind::HeadOut && isPoolChar(PSpeaker->id))
    {
        return {};
    }

    const auto lower = lowered(text);

    // Bots in the speaker's party; the ones named in the line, if any.
    std::vector<Bot*> party;
    std::vector<Bot*> named;
    for (auto* bot : bots)
    {
        auto* PChar = bot->entity();
        if (PChar == nullptr || PChar->PParty != PSpeaker->PParty)
        {
            continue;
        }
        party.push_back(bot);
        if (says(lower, lowered(bot->name)))
        {
            named.push_back(bot);
        }
    }
    if (party.empty() || (request->needsName && named.empty()))
    {
        return {};
    }

    // Whom to follow or assist isn't one of the bots being told to.
    CBattleEntity* PSubject = nullptr;
    std::string    what     = request->what;
    if (request->kind == OrderKind::Follow || request->kind == OrderKind::Assist)
    {
        PSubject = orderSubject(text, request->kind, PSpeaker);
        std::erase_if(named, [&](const Bot* bot) { return bot->charId == PSubject->id; });
        what = fmt::format("{} {}", request->what, PSubject == PSpeaker ? "them" : PSubject->getName());
    }

    // Who the spell is for: a party member named in the line, everyone, or the speaker.
    std::vector<uint32> targets;
    if (!request->onMonster)
    {
        const bool everyone = saysAny(lower, { "everyone", "all", "party", "us", "protectra", "shellra" });
        for (const auto* PMember : PSpeaker->PParty->members)
        {
            const bool isBotNamedAsCaster = std::ranges::any_of(named, [&](const Bot* bot) { return bot->charId == PMember->id; });
            if (everyone || (says(lower, lowered(PMember->getName())) && !isBotNamedAsCaster))
            {
                targets.push_back(PMember->id);
            }
        }
        if (targets.empty())
        {
            targets.push_back(PSpeaker->id);
        }
    }

    const auto order = [&](const Bot* bot)
    {
        return Order{
            .kind      = request->kind,
            .spells    = request->spells,
            .targets   = targets,
            .speakerId = PSpeaker->id,
            .subject   = PSubject != nullptr ? PSubject->id : 0,
            .expires   = timer::now() + std::chrono::seconds(20),
        };
    };

    std::vector<OrderPlan> plans;

    // One bot carries it out: the leader when they are a bot, else whoever heard it. The flag sits on the party.
    if (request->kind == OrderKind::HeadOut)
    {
        Bot* who = party.front();
        for (auto* bot : party)
        {
            auto* PChar = bot->entity();
            if (PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
            {
                who = bot;
                break;
            }
        }
        plans.push_back(OrderPlan{ who, order(who), "You were just asked to head out to a camp and the party is going." });
        return plans;
    }

    // Party-wide requests go to everyone asked.
    if (request->kind == OrderKind::Attack || request->kind == OrderKind::Stop || request->kind == OrderKind::Rest ||
        request->kind == OrderKind::Stay || request->kind == OrderKind::Follow || request->kind == OrderKind::StopPull || request->kind == OrderKind::Camp ||
        request->kind == OrderKind::Assist)
    {
        for (auto* bot : named.empty() ? party : named)
        {
            if (PSubject == nullptr || bot->charId != PSubject->id)
            {
                // A bot still on its way from another zone can't be camping, resting or staying "here".
                // It takes the order (the camp is set for the party) but says what is true.
                const auto* PBot      = bot->entity();
                const bool  elsewhere = PBot != nullptr && PBot->loc.zone != nullptr && PSpeaker != nullptr && PSpeaker->loc.zone != nullptr &&
                                       PBot->getZone() != PSpeaker->getZone();
                if (elsewhere && (request->kind == OrderKind::Camp || request->kind == OrderKind::Rest || request->kind == OrderKind::Stay))
                {
                    plans.push_back(OrderPlan{ bot, order(bot), fmt::format("You were just asked to {}, but you are still in another zone on your way to the party. Say you're on your way.", what) });
                    continue;
                }
                plans.push_back(OrderPlan{ bot, order(bot), fmt::format("You were just asked to {} and you're doing it.", what) });
            }
        }
        return plans;
    }

    // One bot that can do it: a named one if it can, else the best suited.
    auto& pool    = named.empty() ? party : named;
    auto  capable = pool;
    std::erase_if(capable,
                  [&](Bot* bot)
                  {
                      auto* PChar = bot->entity();
                      if (request->kind == OrderKind::Pull)
                      {
                          return false;
                      }
                      if (request->kind == OrderKind::Charm)
                      {
                          return PChar == nullptr || PChar->GetMJob() != Job::BST || !charutils::hasAbility(PChar, ABILITY_CHARM);
                      }
                      return request->kind == OrderKind::Provoke ? !canProvoke(PChar) : !canCastAny(PChar, request->spells);
                  });
    std::ranges::stable_sort(capable,
                             [&](const Bot* a, const Bot* b)
                             {
                                 return preference(a->entity()->GetMJob(), a->entity()->GetMLevel(), request->kind) <
                                        preference(b->entity()->GetMJob(), b->entity()->GetMLevel(), request->kind);
                             });

    if (!capable.empty())
    {
        plans.push_back(OrderPlan{ capable.front(), order(capable.front()), fmt::format("You were just asked to {} and you're doing it now.", request->what) });
    }
    else
    {
        // Answer from a bot whose job gets it later, if there is one, with the real reason; the model fills a vague one with wrong game lore.
        auto* PAnswer = pool.front();
        for (auto* bot : pool)
        {
            if (learnLevel(bot->entity()->GetMJob(), *request) != kNever)
            {
                PAnswer = bot;
                break;
            }
        }
        plans.push_back(OrderPlan{ PAnswer, std::nullopt, cantNote(PAnswer->entity(), *request) });
    }
    return plans;
}

auto parsesOrder(const std::string& text) -> bool
{
    return parse(text).has_value();
}

// A brain reply with no orders must not be re-read as one of these.
auto suppressOrderFallback(const std::string& text) -> bool
{
    const auto t = lowered(text);
    return orderFollowNegated(t) || orderWhereFrom(t);
}

} // namespace bots
