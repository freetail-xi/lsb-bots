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
    bool needsName{}; // "Name kill X": only the named bot. "kill it" / "kill the X" does not need a name.
};

auto nextAlphaWord(const std::string& text, std::size_t& pos) -> std::string_view
{
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])) != 0)
    {
        ++pos;
    }
    const auto start = pos;
    while (pos < text.size() && std::isalpha(static_cast<unsigned char>(text[pos])) != 0)
    {
        ++pos;
    }
    return std::string_view(text).substr(start, pos - start);
}

// Praise sitting on the word, with only spaces between it and "kill". "nice kill that" is talk.
// "good, kill" is not: a comma starts a new sentence.
auto praiseWord(const std::string_view word) -> bool
{
    return word == "nice" || word == "good" || word == "fast" || word == "great" || word == "clean" || word == "solid";
}

// A filler is not a bot's name. "please kill them", "go kill bats", "let's kill it", and "start killing" are still orders.
// "lets" and "let's" are the same word once the apostrophe is dropped.
auto fillerWord(const std::string_view word) -> bool
{
    return word == "please" || word == "plz" || word == "pls" || word == "just" || word == "go" || word == "now" || word == "hey" ||
           word == "ok" || word == "okay" || word == "lets" || word == "let's" || word == "let" || word == "you" || word == "can" ||
           word == "could" || word == "would" || word == "will" || word == "everyone" || word == "all" || word == "somebody" ||
           word == "someone" || word == "guys" || word == "start" || word == "keep";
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

// Fillers and names count only in the current sentence. ". , ! ? ; :" start a new one.
auto sentenceStart(const std::string& text, const std::size_t at) -> std::size_t
{
    std::size_t start = 0;
    for (std::size_t i = 0; i < at && i < text.size(); ++i)
    {
        switch (text[i])
        {
            case '.':
            case ',':
            case '!':
            case '?':
            case ';':
            case ':':
                start = i + 1;
                break;
            default:
                break;
        }
    }
    return start;
}

// True when this sentence names no bot: no words, or only fillers ("please", "let's kill").
auto onlyFillersBefore(const std::string& text, const std::size_t at) -> bool
{
    std::size_t i = sentenceStart(text, at);
    while (i < at)
    {
        if (std::isalpha(static_cast<unsigned char>(text[i])) == 0)
        {
            ++i;
            continue;
        }
        const auto start = i;
        while (i < at && std::isalpha(static_cast<unsigned char>(text[i])) != 0)
        {
            ++i;
        }
        if (!fillerWord(std::string_view(text).substr(start, i - start)))
        {
            return false;
        }
    }
    return true;
}

// The word before `at` when nothing but spaces separates them. A comma or a period means there is no such word.
auto spacedWordBefore(const std::string& text, const std::size_t at) -> std::string_view
{
    std::size_t i = at;
    while (i > 0 && std::isspace(static_cast<unsigned char>(text[i - 1])) != 0)
    {
        --i;
    }
    if (i == 0 || std::isalpha(static_cast<unsigned char>(text[i - 1])) == 0)
    {
        return {};
    }
    const auto end = i;
    while (i > 0 && std::isalpha(static_cast<unsigned char>(text[i - 1])) != 0)
    {
        --i;
    }
    return std::string_view(text).substr(i, end - i);
}

// "we're killing it" and "you're killing it" are talk. Apostrophes are already dropped, so those words are "were" and "youre".
auto killingTalk(const std::string_view word) -> bool
{
    return praiseWord(word) || word == "were" || word == "youre" || word == "theyre" || word == "im" || word == "hes" || word == "shes" ||
           word == "are" || word == "was";
}

// An order to kill, not praise. "kill", "kill!", "kill it", "start killing", "please kill them", or "Krok kill that".
// "nice kill", "good kill", "that was a fast kill", and "we're killing it" are not.
// "good, kill the next one" and "nice. kill the bat" are: praise does not cross a break.
auto killLine(const std::string& raw) -> KillLine
{
    const auto text = dropInteriorApostrophes(raw);
    for (auto at = text.find("kill"); at != std::string::npos; at = text.find("kill", at + 4))
    {
        const bool startOk = at == 0 || std::isalpha(static_cast<unsigned char>(text[at - 1])) == 0;
        if (!startOk)
        {
            continue;
        }
        const bool killing = at + 7 <= text.size() && text.compare(at, 7, "killing") == 0 &&
                             (at + 7 == text.size() || std::isalpha(static_cast<unsigned char>(text[at + 7])) == 0);
        const auto end = at + (killing ? std::size_t{ 7 } : std::size_t{ 4 });
        if (!killing)
        {
            const bool endOk = end >= text.size() || std::isalpha(static_cast<unsigned char>(text[end])) == 0;
            if (!endOk)
            {
                continue;
            }
        }
        auto       pos    = end;
        const auto target = nextAlphaWord(text, pos);
        // "kill the" with nothing after it is not an order. A bare "kill" or "kill!" is.
        if (target == "the" && nextAlphaWord(text, pos).empty())
        {
            continue;
        }
        const auto prev = spacedWordBefore(text, at);
        if (killing)
        {
            if (killingTalk(prev))
            {
                continue;
            }
        }
        else if (praiseWord(prev))
        {
            continue;
        }
        // Nothing in this sentence, or only fillers: the whole party. A name in this sentence: only that bot.
        if (onlyFillersBefore(text, at))
        {
            return KillLine{ true, false };
        }
        return KillLine{ true, true };
    }
    return {};
}

struct Request
{
    OrderKind            kind{};
    std::vector<SpellID> spells;
    bool                 onMonster{};
    const char*          what{};
    bool                 needsName{}; // only when a bot is named in the line
};

auto parse(const std::string& text) -> std::optional<Request>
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
    // "kill", "kill the bat", and "Krok kill that" are attacks. "nice kill" and "we're killing it" are not.
    // "good, kill the next one" is an attack: praise does not cross a comma. "don't kill" and "no more killing" are not.
    const bool killRefused = negatedPhrase(t, "kill") || negatedPhrase(t, "killing") || negatedPhrase(t, "attack") ||
                             saysAny(t, { "no kill", "no killing", "not kill", "not killing", "no more kill", "no more killing", "no attack", "not attack",
                                          "not attacking", "no more attack", "no more attacking" });
    const auto killed = killLine(t);
    const bool helpMe = says(t, "help me") && !says(t, "help with");
    const bool attackWord = saysAny(t, { "attack", "attacking", "engage", "get it" });
    if (!killRefused && (attackWord || killed.hit || helpMe))
    {
        return Request{ OrderKind::Attack, {}, true, "attack the monster", killed.needsName && !attackWord && !helpMe };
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
    const auto request = parse(text);
    if (!request || PSpeaker == nullptr || PSpeaker->PParty == nullptr)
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
