// Model chat, after tidy (the reply loop) or oneLine (an orb say/tell). No server types.
// tests/chat_guard_test.cc compiles this header on its own.
//
// stripJunkTail drops a junk suffix: '?', U+FFFD, controls, invalid UTF-8, and non-ASCII
// that is not kana, kanji, or normal punctuation. Trailing spaces do not hide that suffix.
// A single '?' drops only itself, so "you up?" stays "you up" and "ok?" stays "ok".
// Two or more '?', or any other junk, also drop a 1-2 letter token glued on, unless
// that token is a short real reply (shortReply). "...low aggro! d???" becomes "...low aggro!".
//
// replyProblem returns a reason, or empty when the stripped line may be posted.
// Checked in this order: invalid UTF-8, a control, U+FFFD, six of the same character,
// a digit run longer than 6, fewer than 3 letters, letters under half the non-space
// characters. Letters are ASCII A-Z plus kana and kanji (the same ranges as jpLineProblem).
// "lol" has 3 letters, so it passes. A 1-2 letter line passes only when those letters are
// a short real reply the old path already sent: k ok no hi yo ya gg ty np kk wp gl hf gj wb.
// A price is 1 to 8 digits with a non-zero digit, and that token is exempt from both run
// checks, so "selling for 15000" and "selling for 10000000" pass and a string of zeros
// does not. A time passes because ':' splits the digits ("back at 18:00").

#pragma once

#include <array>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

namespace chatguard
{

struct Unit
{
    std::size_t begin{};
    std::size_t end{};
    char32_t    cp{};
    bool        invalid{};
};

inline auto isAsciiLetter(const char32_t cp) -> bool
{
    return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z');
}

inline auto isDigit(const char32_t cp) -> bool
{
    return cp >= '0' && cp <= '9';
}

// Kana and kanji, matching jpLineProblem's letter ranges.
inline auto isJpLetter(const char32_t cp) -> bool
{
    const bool kana = (cp >= 0x3040 && cp <= 0x309F) || (cp >= 0x30A0 && cp <= 0x30FF) || (cp >= 0x31F0 && cp <= 0x31FF) ||
                      (cp >= 0xFF66 && cp <= 0xFF9D);
    const bool cjk = (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF);
    return kana || cjk;
}

inline auto isLetter(const char32_t cp) -> bool
{
    return isAsciiLetter(cp) || isJpLetter(cp);
}

inline auto isKeptPunct(const char32_t cp) -> bool
{
    if (cp < 0x80)
    {
        return cp == '.' || cp == '!' || cp == ',' || cp == ';' || cp == ':' || cp == '\'' || cp == '"' || cp == '-' || cp == '(' || cp == ')' ||
               cp == '[' || cp == ']';
    }
    return cp == 0x3001 || cp == 0x3002 || cp == 0x300C || cp == 0x300D || cp == 0x300E || cp == 0x300F || cp == 0xFF01 || cp == 0xFF1F ||
           cp == 0x2026;
}

inline auto isSpace(const char32_t cp) -> bool
{
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0x3000 || cp == 0x00A0;
}

inline auto shortReply(const std::string_view word) -> bool
{
    static constexpr std::array<std::string_view, 15> words = {
        "k", "ok", "no", "hi", "yo", "ya", "gg", "ty", "np", "kk", "wp", "gl", "hf", "gj", "wb",
    };
    for (const auto one : words)
    {
        if (one == word)
        {
            return true;
        }
    }
    return false;
}

inline auto decode(const std::string_view text) -> std::vector<Unit>
{
    std::vector<Unit> units;
    std::size_t       i = 0;
    while (i < text.size())
    {
        const auto      lead  = static_cast<unsigned char>(text[i]);
        const auto      start = i;
        auto            need  = 0;
        char32_t        cp    = 0;
        if (lead < 0x80)
        {
            units.push_back(Unit{ start, i + 1, lead, false });
            ++i;
            continue;
        }
        if (lead >= 0xC2 && lead <= 0xDF)
        {
            need = 2;
            cp   = lead & 0x1F;
        }
        else if (lead >= 0xE0 && lead <= 0xEF)
        {
            need = 3;
            cp   = lead & 0x0F;
        }
        else if (lead >= 0xF0 && lead <= 0xF4)
        {
            need = 4;
            cp   = lead & 0x07;
        }
        else
        {
            units.push_back(Unit{ start, i + 1, 0, true });
            ++i;
            continue;
        }
        if (i + static_cast<std::size_t>(need) > text.size())
        {
            units.push_back(Unit{ start, i + 1, 0, true });
            ++i;
            continue;
        }
        auto conts = true;
        for (int n = 1; n < need; ++n)
        {
            const auto cont = static_cast<unsigned char>(text[i + static_cast<std::size_t>(n)]);
            if ((cont & 0xC0) != 0x80)
            {
                conts = false;
                break;
            }
            cp = (cp << 6) | (cont & 0x3F);
        }
        if (!conts)
        {
            units.push_back(Unit{ start, i + 1, 0, true });
            ++i;
            continue;
        }
        const auto b1 = static_cast<unsigned char>(text[i + 1]);
        auto       overlong = false;
        if (need == 3 && ((lead == 0xE0 && b1 < 0xA0) || (lead == 0xED && b1 >= 0xA0)))
        {
            overlong = true;
        }
        if (need == 4 && ((lead == 0xF0 && b1 < 0x90) || (lead == 0xF4 && b1 >= 0x90)))
        {
            overlong = true;
        }
        if (overlong || cp > 0x10FFFF)
        {
            units.push_back(Unit{ start, i + static_cast<std::size_t>(need), 0, true });
            i += static_cast<std::size_t>(need);
            continue;
        }
        units.push_back(Unit{ start, i + static_cast<std::size_t>(need), cp, false });
        i += static_cast<std::size_t>(need);
    }
    return units;
}

inline auto isJunk(const Unit& unit) -> bool
{
    if (unit.invalid || unit.cp == '?' || unit.cp == 0xFFFD || unit.cp < 0x20 || unit.cp == 0x7F)
    {
        return true;
    }
    if (unit.cp < 0x80)
    {
        return false;
    }
    return !isLetter(unit.cp) && !isKeptPunct(unit.cp);
}

struct Span
{
    std::size_t begin{};
    std::size_t end{};
};

inline auto digitSpan(const std::vector<char32_t>& cps, const std::size_t at) -> Span
{
    auto begin = at;
    while (begin > 0 && isDigit(cps[begin - 1]))
    {
        --begin;
    }
    auto end = at;
    while (end < cps.size() && isDigit(cps[end]))
    {
        ++end;
    }
    return Span{ begin, end };
}

// 1 to 8 digits with a non-zero digit. A run of zeros is not a price.
inline auto plausiblePrice(const std::vector<char32_t>& cps, const Span span) -> bool
{
    const auto n = span.end - span.begin;
    if (n < 1 || n > 8)
    {
        return false;
    }
    for (auto i = span.begin; i < span.end; ++i)
    {
        if (cps[i] != '0')
        {
            return true;
        }
    }
    return false;
}

inline auto foldedToken(const std::vector<Unit>& units, const std::size_t begin, const std::size_t end) -> std::string
{
    std::string word;
    for (auto i = begin; i < end; ++i)
    {
        word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(units[i].cp))));
    }
    return word;
}

} // namespace chatguard

inline auto stripJunkTail(std::string text) -> std::string
{
    const auto units = chatguard::decode(text);
    auto       end   = units.size();
    while (end > 0 && units[end - 1].cp == ' ')
    {
        --end;
    }
    const auto afterSpaces   = end;
    auto       questionMarks = 0;
    auto       otherJunk     = false;
    while (end > 0 && chatguard::isJunk(units[end - 1]))
    {
        if (!units[end - 1].invalid && units[end - 1].cp == '?')
        {
            ++questionMarks;
        }
        else
        {
            otherJunk = true;
        }
        --end;
    }
    if (end == afterSpaces)
    {
        return text;
    }
    // A single question mark is not the "d???" tail. Keep the word in front of it.
    if (otherJunk || questionMarks >= 2)
    {
        auto letterBegin = end;
        while (letterBegin > 0 && chatguard::isAsciiLetter(units[letterBegin - 1].cp))
        {
            --letterBegin;
        }
        const auto letters = end - letterBegin;
        if (letters >= 1 && letters <= 2 && letterBegin > 0 && !chatguard::shortReply(chatguard::foldedToken(units, letterBegin, end)))
        {
            end = letterBegin;
            if (end > 0 && units[end - 1].cp == ' ')
            {
                --end;
            }
        }
    }
    while (end > 0 && units[end - 1].cp == ' ')
    {
        --end;
    }
    if (end == 0)
    {
        return {};
    }
    return text.substr(0, units[end - 1].end);
}

inline auto replyProblem(const std::string_view text) -> std::string
{
    const auto units = chatguard::decode(text);
    std::vector<char32_t> cps;
    cps.reserve(units.size());
    for (const auto& unit : units)
    {
        if (unit.invalid)
        {
            return "invalid utf-8";
        }
        if (unit.cp < 0x20 || unit.cp == 0x7F)
        {
            return "control character";
        }
        if (unit.cp == 0xFFFD)
        {
            return "replacement character";
        }
        cps.push_back(unit.cp);
    }

    std::size_t i = 0;
    while (i < cps.size())
    {
        auto j = i + 1;
        while (j < cps.size() && cps[j] == cps[i])
        {
            ++j;
        }
        if (j - i >= 6)
        {
            auto allowed = false;
            if (chatguard::isDigit(cps[i]))
            {
                allowed = chatguard::plausiblePrice(cps, chatguard::digitSpan(cps, i));
            }
            if (!allowed)
            {
                return "repeated character";
            }
        }
        i = j;
    }

    i = 0;
    while (i < cps.size())
    {
        if (!chatguard::isDigit(cps[i]))
        {
            ++i;
            continue;
        }
        const auto span = chatguard::digitSpan(cps, i);
        if (span.end - span.begin > 6 && !chatguard::plausiblePrice(cps, span))
        {
            return "digit run";
        }
        i = span.end;
    }

    auto        letters   = 0;
    auto        nonspace  = 0;
    auto        jpLetters = 0;
    std::string word;
    for (const auto cp : cps)
    {
        if (chatguard::isSpace(cp))
        {
            continue;
        }
        ++nonspace;
        if (chatguard::isAsciiLetter(cp))
        {
            ++letters;
            word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(cp))));
        }
        else if (chatguard::isJpLetter(cp))
        {
            ++letters;
            ++jpLetters;
        }
    }
    if (letters < 3)
    {
        auto allowed = false;
        if (jpLetters == 0)
        {
            allowed = chatguard::shortReply(word);
        }
        if (!allowed)
        {
            return "fewer than 3 letters";
        }
    }
    if (letters * 2 < nonspace)
    {
        return "letters under half";
    }
    return {};
}

} // namespace bots
