// Join phrases, with no settings and no server types. wantsParty and asksToJoinPlain are this.
// asksToJoin passes PARTY_MAKE_ROOM into asksToJoinWith. tests/join_words_test.cc compiles this alone.

#pragma once

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

inline auto joinLower(std::string text) -> std::string
{
    for (auto& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

// Whole phrase in already-lowered text. "room" in "room for", not in "broom".
inline auto joinPhrase(const std::string& text, const std::string_view phrase) -> bool
{
    for (auto at = text.find(phrase); at != std::string::npos; at = text.find(phrase, at + 1))
    {
        const auto end = at + phrase.size();
        const bool startOk = at == 0 || !std::isalpha(static_cast<unsigned char>(text[at - 1]));
        const bool endOk   = end >= text.size() || !std::isalpha(static_cast<unsigned char>(text[end]));
        if (startOk && endOk)
        {
            return true;
        }
    }
    return false;
}

// "need a whm", "need whm". "need a cure" is not a job.
// war, run, pup, and cor are also ordinary words, so those count only in capitals (WAR).
inline auto joinNeedsJob(const std::string& text) -> bool
{
    static constexpr std::string_view abbrs[] = {
        "war", "mnk", "whm", "blm", "rdm", "thf", "pld", "drk", "bst", "brd", "rng",
        "sam", "nin", "drg", "smn", "blu", "cor", "pup", "dnc", "sch", "geo", "run",
    };
    struct Word
    {
        std::string lower;
        bool        caps{};
    };
    std::vector<Word> words;
    std::string       lower;
    bool              caps = true;
    const auto        flush = [&]()
    {
        if (!lower.empty())
        {
            words.push_back(Word{ lower, caps });
        }
        lower.clear();
        caps = true;
    };
    for (const unsigned char c : text)
    {
        if (std::isalpha(c) || c == '\'')
        {
            lower.push_back(static_cast<char>(std::tolower(c)));
            if (std::isalpha(c) && std::islower(c))
            {
                caps = false;
            }
        }
        else
        {
            flush();
        }
    }
    flush();
    const auto ordinary = [](const std::string_view word)
    {
        return word == "war" || word == "run" || word == "pup" || word == "cor";
    };
    const auto known = [](const std::string_view word)
    {
        for (const auto abbr : abbrs)
        {
            if (abbr == word)
            {
                return true;
            }
        }
        return false;
    };
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (words[i].lower != "need")
        {
            continue;
        }
        for (std::size_t j = i + 1; j < words.size() && j <= i + 4; ++j)
        {
            const auto& word = words[j];
            if (word.lower == "a" || word.lower == "an" || word.lower == "the" || word.lower == "one" || word.lower == "some")
            {
                continue;
            }
            if (!known(word.lower) || (ordinary(word.lower) && !word.caps))
            {
                break;
            }
            return true;
        }
    }
    return false;
}

// The old join words only. A recruiting shout is not one of these.
inline auto asksToJoinPlain(const std::string& text) -> bool
{
    const auto lowered = joinLower(text);
    static constexpr std::string_view words[] = {
        "party", "pt", "group", "grp", "invite", "inv", "join", "team", "lfp", "lfg", "duo",
    };
    for (const auto word : words)
    {
        if (joinPhrase(lowered, word))
        {
            return true;
        }
    }
    return false;
}

// wantsParty is the plain words. PARTY_MAKE_ROOM does not add "need a <job>" or "room for".
inline auto wantsParty(const std::string& text) -> bool
{
    return asksToJoinPlain(text);
}

// makeRoom is PARTY_MAKE_ROOM. The old words always; "room for" and "need a <job>" only while it is on.
inline auto asksToJoinWith(const std::string& text, const bool makeRoom) -> bool
{
    if (makeRoom && (joinPhrase(joinLower(text), "room for") || joinNeedsJob(text)))
    {
        return true;
    }
    return asksToJoinPlain(text);
}

} // namespace bots
