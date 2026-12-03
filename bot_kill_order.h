//
// Kill / attack orders from party chat. No server types: tests/kill_orders_test.cc compiles this
// header on its own. bot_orders.cpp is the only caller in the module.
//
// A line is an order when "kill", "attack", "engage", or "get it" leads a sentence, or the verb is
// "start/keep/go" plus "killing" or "attacking". "can/could/would/will you", "you", "plz", and "hey"
// are a lead-in to that verb, not fillers that can sit anywhere. A sentence that is only fillers plus
// one party bot's name is a vocative and applies to the next sentence that has words. "!!" and "..."
// do not use it up. "time" and "later" refuse the order when they are the object, or the word right
// after it. A sentence that negates kill or attack sets negated. "get it" or "engage" after that
// is not an order. A later "kill" or "attack" still is.
//

#pragma once

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

struct KillOrder
{
    bool        attack{};
    bool        needsName{};
    std::string name{};
    bool        negated{}; // some sentence negated kill/attack. "get it" or "engage" after that is not an order.
    bool        soft{};    // the hit was "engage" or "get it", not "kill" or "attack". An earlier negation drops it.
};

inline auto parseKillOrder(const std::string& line, const std::vector<std::string>& names) -> KillOrder
{
    auto lowerChar = [](const unsigned char c) { return static_cast<char>(std::tolower(c)); };
    auto lowerCopy = [&](const std::string_view in)
    {
        std::string out;
        out.resize(in.size());
        for (std::size_t i = 0; i < in.size(); ++i)
        {
            out[i] = lowerChar(static_cast<unsigned char>(in[i]));
        }
        return out;
    };

    // Straight apostrophe, and U+2019 in "don’t" / "we’re". Interior ones are dropped so "let's" stays "lets".
    auto apostropheLen = [](const std::string& text, const std::size_t i) -> std::size_t
    {
        if (i >= text.size())
        {
            return 0;
        }
        if (text[i] == '\'')
        {
            return 1;
        }
        if (i + 2 < text.size() && static_cast<unsigned char>(text[i]) == 0xE2 && static_cast<unsigned char>(text[i + 1]) == 0x80 &&
            static_cast<unsigned char>(text[i + 2]) == 0x99)
        {
            return 3;
        }
        return 0;
    };
    auto dropInteriorApostrophes = [&](const std::string& text)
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
            out.append(text, i, n != 0 ? n : 1);
            i += n != 0 ? n : 1;
        }
        return out;
    };

    const auto text = dropInteriorApostrophes(lowerCopy(line));

    auto partyName = [&](const std::string_view word) -> std::string
    {
        if (word == "kill" || word == "attack")
        {
            return {};
        }
        for (const auto& name : names)
        {
            if (lowerCopy(name) == word)
            {
                return name;
            }
        }
        return {};
    };

    // Fillers that may sit anywhere in front of the verb, and be trimmed off the end.
    // The polite words are not in this set.
    auto freeFiller = [](const std::string_view word)
    {
        return word == "please" || word == "pls" || word == "ok" || word == "okay" || word == "now" || word == "just" || word == "go" ||
               word == "lets" || word == "let" || word == "somebody" || word == "someone" || word == "everyone" || word == "guys" || word == "all";
    };
    auto modal = [](const std::string_view word) { return word == "can" || word == "could" || word == "would" || word == "will"; };
    auto politeSingle = [](const std::string_view word) { return word == "you" || word == "plz" || word == "hey"; };

    // "start/keep/go killing" and the same with "attacking". "go kill" is the filler "go" plus "kill", not this.
    auto killingVerb = [](const std::vector<std::string_view>& words, const std::size_t i)
    {
        return i + 1 < words.size() && (words[i] == "start" || words[i] == "keep" || words[i] == "go") &&
               (words[i + 1] == "killing" || words[i + 1] == "attacking");
    };

    // 0: not a lead-in. 1 or 2: words consumed ("you"/"plz"/"hey", or "can you"). -1: a bare modal, which is not an order.
    auto politeAt = [&](const std::vector<std::string_view>& words, const std::size_t i) -> int
    {
        if (i >= words.size())
        {
            return 0;
        }
        if (modal(words[i]))
        {
            return (i + 1 < words.size() && words[i + 1] == "you") ? 2 : -1;
        }
        return politeSingle(words[i]) ? 1 : 0;
    };

    auto sentenceNegated = [](const std::vector<std::string_view>& words)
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
    };

    // The object itself, or the word immediately after it. "attack it this time" keeps "time" one word further along.
    auto deadTarget = [](const std::string_view word) { return word == "time" || word == "later"; };
    // Not a target: a degree, a reason, or a clause. "you attack too slow", "kill for a beer".
    auto notATarget = [](const std::string_view word)
    {
        return word == "too" || word == "when" || word == "for" || word == "if" || word == "while" || word == "until" || word == "because" ||
               word == "so" || word == "very" || word == "really" || word == "with" || word == "from" || word == "into" || word == "about" ||
               word == "like" || word == "as";
    };

    auto objectAllowed = [&](const std::vector<std::string_view>& words, std::size_t i, const bool killing)
    {
        auto end = words.size();
        while (end > i && freeFiller(words[end - 1]))
        {
            --end;
        }
        if (i >= end)
        {
            return true;
        }
        std::size_t head = i;
        if (words[i] == "the" || words[i] == "a" || words[i] == "an")
        {
            head = i + 1;
            if (head >= end)
            {
                return false;
            }
        }
        if (killing && words[head] == "it")
        {
            return false;
        }
        if (deadTarget(words[head]))
        {
            return false;
        }
        if (head == i && notATarget(words[head]))
        {
            return false;
        }
        if (head + 1 < end && deadTarget(words[head + 1]))
        {
            return false;
        }
        return true;
    };

    auto sentenceAttack = [&](const std::vector<std::string_view>& words) -> KillOrder
    {
        if (words.empty() || sentenceNegated(words))
        {
            return {};
        }
        std::size_t i = 0;
        auto        skipFillers = [&]()
        {
            while (i < words.size() && freeFiller(words[i]) && !killingVerb(words, i))
            {
                ++i;
            }
        };
        skipFillers();
        const auto lead = politeAt(words, i);
        if (lead < 0)
        {
            return {};
        }
        if (lead > 0)
        {
            i += static_cast<std::size_t>(lead);
            skipFillers();
        }
        KillOrder hit;
        if (i < words.size())
        {
            if (const auto name = partyName(words[i]); !name.empty() && !killingVerb(words, i))
            {
                hit.needsName = true;
                hit.name      = name;
                ++i;
                skipFillers();
                const auto after = politeAt(words, i);
                if (after < 0)
                {
                    return {};
                }
                if (after > 0)
                {
                    i += static_cast<std::size_t>(after);
                    skipFillers();
                }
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
            hit.attack = true;
            return hit;
        }
        // "engage" and "get it" are the soft order. An earlier negation drops them in take().
        // "let me get it" does not lead: "me" sits between the filler and the verb.
        if (words[i] == "engage")
        {
            if (!objectAllowed(words, i + 1, false))
            {
                return {};
            }
            hit.attack = true;
            hit.soft   = true;
            return hit;
        }
        if (i + 1 < words.size() && words[i] == "get" && words[i + 1] == "it" && objectAllowed(words, i + 2, false))
        {
            hit.attack = true;
            hit.soft   = true;
            return hit;
        }
        if (killingVerb(words, i) && objectAllowed(words, i + 2, true))
        {
            hit.attack = true;
            return hit;
        }
        return {};
    };

    // Fillers (and one polite lead-in) plus exactly one party name, and nothing else.
    auto vocativeName = [&](const std::vector<std::string_view>& words) -> std::string
    {
        if (words.empty())
        {
            return {};
        }
        std::string found;
        for (std::size_t i = 0; i < words.size();)
        {
            if (freeFiller(words[i]))
            {
                ++i;
                continue;
            }
            const auto lead = politeAt(words, i);
            if (lead < 0)
            {
                return {};
            }
            if (lead > 0)
            {
                i += static_cast<std::size_t>(lead);
                continue;
            }
            const auto name = partyName(words[i]);
            if (name.empty() || !found.empty())
            {
                return {};
            }
            found = name;
            ++i;
        }
        return found;
    };

    std::vector<std::string_view> words;
    bool                          carry = false;
    std::string                   carried;
    bool                          lineNegated = false;
    // "don't attack" and "no killing" are a negation of the verb, not of some other word in the line.
    auto negatesKill = [](const std::vector<std::string_view>& sentence) -> bool
    {
        bool neg  = false;
        bool verb = false;
        for (std::size_t i = 0; i < sentence.size(); ++i)
        {
            if (sentence[i] == "dont" || sentence[i] == "no" || sentence[i] == "stop" || sentence[i] == "never" || sentence[i] == "cant" ||
                sentence[i] == "cannot")
            {
                neg = true;
            }
            if (sentence[i] == "do" && i + 1 < sentence.size() && sentence[i + 1] == "not")
            {
                neg = true;
            }
            if (sentence[i] == "kill" || sentence[i] == "killing" || sentence[i] == "attack" || sentence[i] == "attacking" || sentence[i] == "engage")
            {
                verb = true;
            }
            if (sentence[i] == "get" && i + 1 < sentence.size() && sentence[i + 1] == "it")
            {
                verb = true;
            }
        }
        return neg && verb;
    };
    const auto take = [&]() -> KillOrder
    {
        if (words.empty())
        {
            // "!!" and "..." are sentences with no words. They do not drop the vocative.
            return {};
        }
        if (negatesKill(words))
        {
            lineNegated = true;
        }
        if (const auto name = vocativeName(words); !name.empty())
        {
            carry   = true;
            carried = name;
            words.clear();
            return {};
        }
        auto hit = sentenceAttack(words);
        if (hit.attack && carry && !hit.needsName)
        {
            hit.needsName = true;
            hit.name      = carried;
        }
        // "no killing, get it" and "never attack, engage": the soft verb is not a new order.
        // "no killing, kill the bat" still is. The fallback in parse() sees negated either way.
        if (hit.attack && hit.soft && lineNegated)
        {
            hit = {};
        }
        // A sentence that had words uses the vocative up, hit or not. "Krok, nice. kill" is the whole party.
        carry = false;
        carried.clear();
        words.clear();
        return hit;
    };
    auto withNegated = [&](KillOrder hit) -> KillOrder
    {
        hit.negated = lineNegated;
        return hit;
    };

    for (std::size_t at = 0; at < text.size();)
    {
        const auto c = static_cast<unsigned char>(text[at]);
        if (text[at] == '.' || text[at] == ',' || text[at] == '!' || text[at] == '?' || text[at] == ';' || text[at] == ':' || text[at] == '\n' ||
            text[at] == '\r')
        {
            if (const auto hit = take(); hit.attack)
            {
                return withNegated(hit);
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
    return withNegated(take());
}

} // namespace bots
