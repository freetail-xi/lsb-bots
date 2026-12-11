// Model chat, after tidy (the reply loop) or oneLine (an orb say/tell). No server types.
// tests/chat_guard_test.cc compiles this header on its own.
//
// stripJunkTail drops a junk suffix only. One trailing '?' after a word, number, or
// bracket stays, and so do "??" and "?!". The suffix that drops is U+FFFD, a control,
// invalid UTF-8, or other non-ASCII garbage, plus the "d???" shape: sentence
// punctuation, a space, a 1-2 letter fragment, and 2+ '?' ("...low aggro! d???"
// becomes "...low aggro!"). It never cuts inside a word. "PASS d???" drops too, so
// the stay-quiet word still matches. Trailing spaces do not hide that suffix.
//
// replyProblem returns a reason, or empty when the line may be posted. When in doubt
// the line passes. Digits in a price, time, or level, and runs of '.' '!' '?', do not
// count against the letter ratio. A letter run fails at 10 of the same letter; a digit
// or symbol run fails at 6. A price is 1-8 digits, no leading zero, with a non-zero
// digit. A 1-2 letter short reply has to be one contiguous token. Two kana or kanji
// are enough. The same word five times in a row fails.
//
// guardReply strips, then checks. A blank stays blank. A line that was only garbage
// is a rejection (the reason comes from the text before the strip).

#pragma once

#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

namespace chatguard
{

inline constexpr std::int64_t kRejectWindowMs = 2 * 60 * 1000;
inline constexpr std::int64_t kSkipRetryMs    = 5 * 60 * 1000;
inline constexpr int          kRejectsToTrip  = 5;
inline constexpr std::int64_t kRejectLogMs    = 60 * 1000;

struct Unit
{
    std::size_t begin{};
    std::size_t end{};
    char32_t    cp{};
    bool        invalid{};
};

struct RejectBreaker
{
    int          consecutive{0};
    std::int64_t windowStartMs{-1};
    std::int64_t skipUntilMs{0};
};

struct RejectLog
{
    std::int64_t lastMs{-1};
    int          held{0};
};

struct RejectNote
{
    bool emit{false};
    int  more{0};
};

inline auto isAsciiLetter(const char32_t cp) -> bool
{
    return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z');
}

inline auto isDigit(const char32_t cp) -> bool
{
    return cp >= '0' && cp <= '9';
}

inline auto isLatinLetter(const char32_t cp) -> bool
{
    if (cp < 0x00C0 || cp > 0x024F)
    {
        return false;
    }
    return cp != 0x00D7 && cp != 0x00F7;
}

// Kana and kanji, matching jpLineProblem's letter ranges, plus the iteration mark 々.
inline auto isJpLetter(const char32_t cp) -> bool
{
    const bool kana = (cp >= 0x3040 && cp <= 0x309F) || (cp >= 0x30A0 && cp <= 0x30FF) || (cp >= 0x31F0 && cp <= 0x31FF) ||
                      (cp >= 0xFF66 && cp <= 0xFF9D);
    const bool cjk = (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) || cp == 0x3005;
    return kana || cjk;
}

inline auto isLetter(const char32_t cp) -> bool
{
    return isAsciiLetter(cp) || isJpLetter(cp) || isLatinLetter(cp);
}

inline auto isKeptPunct(const char32_t cp) -> bool
{
    if (cp < 0x80)
    {
        return cp == '.' || cp == '!' || cp == ',' || cp == ';' || cp == ':' || cp == '\'' || cp == '"' || cp == '-' || cp == '(' || cp == ')' ||
               cp == '[' || cp == ']';
    }
    return cp == 0x3001 || cp == 0x3002 || cp == 0x300C || cp == 0x300D || cp == 0x300E || cp == 0x300F || cp == 0xFF01 || cp == 0xFF0E ||
           cp == 0xFF1F || cp == 0x2026 || cp == 0x3010 || cp == 0x3011 || cp == 0x00AB || cp == 0x00BB || cp == 0xFF08 || cp == 0xFF09 ||
           cp == 0x301C || cp == 0xFF5E || cp == 0x2018 || cp == 0x2019 || cp == 0x201C || cp == 0x201D;
}

inline auto isLightPunct(const char32_t cp) -> bool
{
    if (cp < 0x80)
    {
        return std::string_view(".!?,;:'\"-()[]/\\^<>").find(static_cast<char>(cp)) != std::string_view::npos;
    }
    return isKeptPunct(cp);
}

inline auto isIgnoredRun(const char32_t cp) -> bool
{
    return cp == '.' || cp == '!' || cp == '?' || cp == 0x2026 || cp == 0xFF01 || cp == 0xFF0E || cp == 0xFF1F || cp == 0x3002;
}

inline auto isSpace(const char32_t cp) -> bool
{
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0x3000 || cp == 0x00A0;
}

inline auto isInvisible(const char32_t cp) -> bool
{
    if (cp >= 0x200B && cp <= 0x200F)
    {
        return true;
    }
    if (cp >= 0x2028 && cp <= 0x202E)
    {
        return true;
    }
    return cp >= 0x2066 && cp <= 0x2069;
}

inline auto isControl(const char32_t cp) -> bool
{
    return cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F);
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
        const auto lead  = static_cast<unsigned char>(text[i]);
        const auto start = i;
        auto       need  = 0;
        char32_t   cp    = 0;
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
        const auto b1       = static_cast<unsigned char>(text[i + 1]);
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

inline auto appendCp(std::string& out, const char32_t cp) -> void
{
    auto ch = cp;
    if (cp < 0x80)
    {
        ch = static_cast<char32_t>(std::tolower(static_cast<unsigned char>(cp)));
    }
    if (ch < 0x80)
    {
        out.push_back(static_cast<char>(ch));
        return;
    }
    if (ch < 0x800)
    {
        out.push_back(static_cast<char>(0xC0 | (ch >> 6)));
        out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        return;
    }
    if (ch < 0x10000)
    {
        out.push_back(static_cast<char>(0xE0 | (ch >> 12)));
        out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        return;
    }
    out.push_back(static_cast<char>(0xF0 | (ch >> 18)));
    out.push_back(static_cast<char>(0x80 | ((ch >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
}

// Curly quotes, dashes, and the ellipsis become their ASCII spellings. Everything else,
// including U+FFFD and broken UTF-8, is left so the check can still see it.
inline auto normalizePunct(const std::string_view text) -> std::string
{
    const auto  units = decode(text);
    std::string out;
    out.reserve(text.size());
    for (const auto& unit : units)
    {
        if (unit.invalid)
        {
            out.append(text.data() + unit.begin, unit.end - unit.begin);
            continue;
        }
        if (unit.cp == 0x2018 || unit.cp == 0x2019)
        {
            out.push_back('\'');
            continue;
        }
        if (unit.cp == 0x201C || unit.cp == 0x201D)
        {
            out.push_back('"');
            continue;
        }
        if (unit.cp == 0x2013 || unit.cp == 0x2014)
        {
            out.push_back('-');
            continue;
        }
        if (unit.cp == 0x2026)
        {
            out += "...";
            continue;
        }
        out.append(text.data() + unit.begin, unit.end - unit.begin);
    }
    return out;
}

// FFXI shows ASCII. Curly quotes, dashes, and an ellipsis become plain ones.
// Kana, kanji, latin letters, and anything else are dropped.
inline auto toAscii(const std::string_view text) -> std::string
{
    const auto  units = decode(text);
    std::string out;
    out.reserve(text.size());
    for (const auto& unit : units)
    {
        if (unit.invalid)
        {
            continue;
        }
        if (unit.cp < 0x80)
        {
            out.push_back(static_cast<char>(unit.cp));
            continue;
        }
        if (unit.cp == 0x2018 || unit.cp == 0x2019)
        {
            out.push_back('\'');
            continue;
        }
        if (unit.cp == 0x201C || unit.cp == 0x201D)
        {
            out.push_back('"');
            continue;
        }
        if (unit.cp == 0x2013 || unit.cp == 0x2014)
        {
            out.push_back('-');
            continue;
        }
        if (unit.cp == 0x2026)
        {
            out += "...";
        }
    }
    return out;
}

inline auto isSentencePunct(const char32_t cp) -> bool
{
    return cp == '.' || cp == '!' || cp == '?' || cp == 0x3002 || cp == 0xFF01 || cp == 0xFF0E || cp == 0xFF1F;
}

inline auto isTailGarbage(const Unit& unit) -> bool
{
    if (unit.invalid || unit.cp == 0xFFFD || isControl(unit.cp) || isInvisible(unit.cp))
    {
        return true;
    }
    if (unit.cp < 0x80)
    {
        return false;
    }
    return !isLetter(unit.cp) && !isKeptPunct(unit.cp);
}

struct Fragment
{
    bool        shaped{};
    bool        afterPunct{};
    std::size_t lettersBegin{};
    std::size_t cut{};
};

// A space, then 1-2 ASCII letters, sitting at `end` (exclusive). Cut drops that space.
inline auto junkFragment(const std::vector<Unit>& units, const std::size_t end) -> Fragment
{
    Fragment out;
    auto     lettersBegin = end;
    while (lettersBegin > 0 && isAsciiLetter(units[lettersBegin - 1].cp))
    {
        --lettersBegin;
    }
    const auto letters = end - lettersBegin;
    if (letters < 1 || letters > 2 || lettersBegin == 0 || units[lettersBegin - 1].cp != ' ')
    {
        return out;
    }
    out.shaped       = true;
    out.lettersBegin = lettersBegin;
    out.cut          = lettersBegin - 1;
    if (lettersBegin >= 2)
    {
        out.afterPunct = isSentencePunct(units[lettersBegin - 2].cp);
    }
    return out;
}

inline auto quietLetters(const std::vector<Unit>& units, const std::size_t stop) -> bool
{
    std::string word;
    for (std::size_t i = 0; i < stop; ++i)
    {
        if (!units[i].invalid && isAsciiLetter(units[i].cp))
        {
            word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(units[i].cp))));
        }
    }
    return word == "pass" || word == "none";
}

inline auto isEmote(const std::string_view text) -> bool
{
    std::string folded;
    folded.reserve(text.size());
    for (const unsigned char c : text)
    {
        if (c == ' ' && folded.empty())
        {
            continue;
        }
        folded.push_back(static_cast<char>(std::tolower(c)));
    }
    while (!folded.empty() && folded.back() == ' ')
    {
        folded.pop_back();
    }
    static constexpr std::array<std::string_view, 11> emotes = {
        "o/", "\\o/", ":)", ":(", "^^", ":d", "xd", "<3", "-,-", ":-)", ":-(",
    };
    for (const auto one : emotes)
    {
        if (one == folded)
        {
            return true;
        }
    }
    return false;
}

inline auto hasClock(const std::vector<char32_t>& cps) -> bool
{
    std::size_t i = 0;
    while (i < cps.size())
    {
        if (!isDigit(cps[i]))
        {
            ++i;
            continue;
        }
        const auto start = i;
        while (i < cps.size() && isDigit(cps[i]))
        {
            ++i;
        }
        const auto digits = i - start;
        if (digits >= 1 && digits <= 2 && i + 2 < cps.size() && cps[i] == ':' && isDigit(cps[i + 1]) && isDigit(cps[i + 2]))
        {
            return true;
        }
    }
    return false;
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

// 1 to 8 digits, a non-zero digit, and no leading zero. A run of zeros is not a price.
inline auto plausiblePrice(const std::vector<char32_t>& cps, const Span span) -> bool
{
    const auto n = span.end - span.begin;
    if (n < 1 || n > 8)
    {
        return false;
    }
    if (n > 1 && cps[span.begin] == '0')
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

inline auto hasRepeatedWord(const std::vector<char32_t>& cps) -> bool
{
    std::string previous;
    std::string token;
    auto        run  = 0;
    const auto  take = [&]() -> bool
    {
        if (token.empty())
        {
            return false;
        }
        if (token == previous)
        {
            ++run;
        }
        else
        {
            previous = token;
            run      = 1;
        }
        token.clear();
        return run >= 5;
    };
    for (const auto cp : cps)
    {
        if (isSpace(cp))
        {
            if (take())
            {
                return true;
            }
            continue;
        }
        appendCp(token, cp);
    }
    return take();
}

// True when this first failure should be sent once more. Five failures inside two
// minutes, across whoever is chatting, skip the retry for five minutes.
inline auto noteBadReply(RejectBreaker& breaker, const std::int64_t nowMs) -> bool
{
    if (breaker.skipUntilMs > nowMs)
    {
        return false;
    }
    if (breaker.windowStartMs < 0 || nowMs < breaker.windowStartMs || nowMs - breaker.windowStartMs > kRejectWindowMs)
    {
        breaker.consecutive   = 1;
        breaker.windowStartMs = nowMs;
    }
    else
    {
        ++breaker.consecutive;
    }
    if (breaker.consecutive >= kRejectsToTrip)
    {
        breaker.skipUntilMs   = nowMs + kSkipRetryMs;
        breaker.consecutive   = 0;
        breaker.windowStartMs = -1;
        return false;
    }
    return true;
}

inline auto noteGoodReply(RejectBreaker& breaker) -> void
{
    // A good line ends the streak. It does not open the retry skip early: that
    // runs until its five minutes are up, or a broken worker keeps doubling.
    breaker.consecutive   = 0;
    breaker.windowStartMs = -1;
}

// One log line per bot per minute. `more` is how many were held back since the last one.
inline auto noteRejectLog(RejectLog& log, const std::int64_t nowMs) -> RejectNote
{
    if (log.lastMs >= 0 && nowMs >= log.lastMs && nowMs - log.lastMs < kRejectLogMs)
    {
        ++log.held;
        return {};
    }
    const auto more = log.held;
    log.held        = 0;
    log.lastMs      = nowMs;
    return RejectNote{ true, more };
}

} // namespace chatguard

inline auto stripJunkTail(std::string text) -> std::string
{
    const auto units = chatguard::decode(text);
    if (units.empty())
    {
        return text;
    }
    auto end = units.size();
    while (end > 0 && !units[end - 1].invalid && chatguard::isSpace(units[end - 1].cp))
    {
        --end;
    }
    const auto contentEnd      = end;
    auto       strippedGarbage = false;
    while (end > 0 && chatguard::isTailGarbage(units[end - 1]))
    {
        strippedGarbage = true;
        --end;
    }
    if (strippedGarbage)
    {
        const auto frag = chatguard::junkFragment(units, end);
        if (frag.shaped && (frag.afterPunct || chatguard::quietLetters(units, frag.lettersBegin)))
        {
            end = frag.cut;
        }
    }
    auto q  = end;
    auto qm = 0;
    while (q > 0 && !units[q - 1].invalid && units[q - 1].cp == '?')
    {
        ++qm;
        --q;
    }
    if (qm >= 2)
    {
        const auto frag = chatguard::junkFragment(units, q);
        if (frag.shaped && (frag.afterPunct || chatguard::quietLetters(units, frag.lettersBegin)))
        {
            end = frag.cut;
        }
    }
    while (end > 0 && !units[end - 1].invalid && chatguard::isSpace(units[end - 1].cp))
    {
        --end;
    }
    if (end == 0)
    {
        return {};
    }
    if (end == contentEnd && !strippedGarbage)
    {
        return text;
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
        if (chatguard::isControl(unit.cp))
        {
            return "control character";
        }
        if (chatguard::isInvisible(unit.cp))
        {
            return "invisible character";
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
        const auto run = j - i;
        const auto cp  = cps[i];
        if (chatguard::isDigit(cp) && run >= 6 && !chatguard::plausiblePrice(cps, chatguard::digitSpan(cps, i)))
        {
            return "repeated character";
        }
        if (chatguard::isLetter(cp) && run >= 10)
        {
            return "repeated character";
        }
        if (!chatguard::isDigit(cp) && !chatguard::isLetter(cp) && !chatguard::isIgnoredRun(cp) && run >= 6)
        {
            return "repeated character";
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

    auto        letters     = 0;
    auto        jpLetters   = 0;
    auto        counted     = 0;
    auto        asciiTokens = 0;
    auto        digits      = false;
    std::string token;
    std::string only;
    const auto  flush = [&]()
    {
        if (token.empty())
        {
            return;
        }
        ++asciiTokens;
        if (asciiTokens == 1)
        {
            only = token;
        }
        else
        {
            only.clear();
        }
        token.clear();
    };
    for (const auto cp : cps)
    {
        if (chatguard::isSpace(cp))
        {
            flush();
            continue;
        }
        if (chatguard::isAsciiLetter(cp))
        {
            token.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(cp))));
            ++letters;
            ++counted;
            continue;
        }
        flush();
        if (chatguard::isDigit(cp))
        {
            digits = true;
            continue;
        }
        if (chatguard::isJpLetter(cp) || chatguard::isLatinLetter(cp))
        {
            ++letters;
            ++counted;
            if (chatguard::isJpLetter(cp))
            {
                ++jpLetters;
            }
            continue;
        }
        if (!chatguard::isLightPunct(cp))
        {
            ++counted;
        }
    }
    flush();

    auto shortOk = false;
    if (letters < 3)
    {
        if (jpLetters >= 2)
        {
            shortOk = true;
        }
        else if (chatguard::isEmote(text))
        {
            shortOk = true;
        }
        else if (asciiTokens == 1 && only == "lv" && digits)
        {
            shortOk = true;
        }
        else if (asciiTokens == 1 && chatguard::shortReply(only))
        {
            shortOk = true;
        }
        else if (asciiTokens == 0 && chatguard::hasClock(cps) && counted == 0)
        {
            shortOk = true;
        }
        else if (asciiTokens == 1 && only.size() >= 2 && chatguard::hasClock(cps))
        {
            shortOk = true;
        }
        if (!shortOk)
        {
            return "fewer than 3 letters";
        }
    }
    if (letters * 2 < counted)
    {
        return "letters under half";
    }
    if (chatguard::hasRepeatedWord(cps))
    {
        return "repeated word";
    }
    return {};
}

struct Guarded
{
    std::string text;
    std::string problem;
};

// Strip the junk tail, then decide. Empty in, empty out, no problem: the model said nothing.
// Empty after the strip: the line was garbage, and the reason is from the unstripped text.
inline auto guardReply(std::string text) -> Guarded
{
    const auto before = text;
    text               = stripJunkTail(std::move(text));
    if (text.empty())
    {
        if (before.empty())
        {
            return {};
        }
        auto problem = replyProblem(before);
        if (problem.empty())
        {
            problem = "empty";
        }
        return Guarded{ {}, std::move(problem) };
    }
    auto problem = replyProblem(text);
    if (!problem.empty())
    {
        return Guarded{ {}, std::move(problem) };
    }
    return Guarded{ std::move(text), {} };
}

// English wire, after guardReply. Kana and latin that carried the letter count are gone
// here, so a line that collapses to "!" or "..." is rejected instead of posted.
inline auto asciiWire(std::string text) -> Guarded
{
    text = chatguard::toAscii(text);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
    {
        text.pop_back();
    }
    if (text.empty())
    {
        return Guarded{ {}, "empty" };
    }
    auto problem = replyProblem(text);
    if (!problem.empty())
    {
        return Guarded{ {}, std::move(problem) };
    }
    return Guarded{ std::move(text), {} };
}

} // namespace bots
