//
// ASK_SKIP_CHARS. A comma-separated list of character names. Spaces and line breaks around a
// name are trimmed. The compare ignores case.
// No server types. tests/ask_skip_test.cc compiles this header alone.
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bots::askskip
{

inline auto foldAscii(const std::string_view text) -> std::string
{
    std::string out;
    out.reserve(text.size());
    for (const char ch : text)
    {
        const auto c = static_cast<unsigned char>(ch);
        if (c >= 'A' && c <= 'Z')
        {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        }
        else
        {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

inline auto trimSpaces(std::string_view text) -> std::string_view
{
    const auto pad = [](const char ch) -> bool
    {
        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
    };
    while (!text.empty() && pad(text.front()))
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && pad(text.back()))
    {
        text.remove_suffix(1);
    }
    return text;
}

// Folded names. Empty tokens (spaces, a trailing comma) are dropped, so an empty list matches nothing.
inline auto parseNames(const std::string_view raw) -> std::vector<std::string>
{
    std::vector<std::string> names;
    std::size_t              start = 0;
    while (start <= raw.size())
    {
        const auto comma = raw.find(',', start);
        auto       end   = raw.size();
        if (comma != std::string_view::npos)
        {
            end = comma;
        }
        const auto piece = trimSpaces(raw.substr(start, end - start));
        if (!piece.empty())
        {
            names.push_back(foldAscii(piece));
        }
        if (comma == std::string_view::npos)
        {
            break;
        }
        start = comma + 1;
    }
    return names;
}

// Exact folded match. A shorter or longer name is not a hit, so "Dd" and "Dddx" are not "Ddd".
inline auto nameListed(const std::vector<std::string>& names, const std::string_view name) -> bool
{
    if (names.empty() || name.empty())
    {
        return false;
    }
    const auto folded = foldAscii(name);
    for (const auto& one : names)
    {
        if (one == folded)
        {
            return true;
        }
    }
    return false;
}

inline auto skips(const std::string_view list, const std::string_view name) -> bool
{
    return nameListed(parseNames(list), name);
}

// A say, or helpers off with no open ask, never reads the skip list. Otherwise the caller checks it.
enum class NoteGate : std::uint8_t
{
    Ignore = 0,
    Check,
};

inline auto noteGate(const bool shout, const bool tell, const bool helpersOn, const bool openAsk) -> NoteGate
{
    if (!shout && !tell)
    {
        return NoteGate::Ignore;
    }
    if (!helpersOn && !openAsk)
    {
        return NoteGate::Ignore;
    }
    return NoteGate::Check;
}

// An open ask whose target is now listed. A helper window that is still open keeps waiting.
// If that player leads the party, the ask stays open so the window is still polled.
// Help already started, or a name that is not listed, stays as it was.
enum class ListedAsk : std::uint8_t
{
    Keep = 0,
    CloseWait,
    WaitOpen,
    GiveUp,
};

inline auto listedOpenAsk(const bool openAsk, const bool helpStarted, const bool listed, const bool helpersOn, const bool windowOpen, const bool windowDue, const bool leadsParty) -> ListedAsk
{
    if (!openAsk || helpStarted || !listed)
    {
        return ListedAsk::Keep;
    }
    if (helpersOn && windowOpen && !windowDue)
    {
        if (leadsParty)
        {
            return ListedAsk::WaitOpen;
        }
        return ListedAsk::CloseWait;
    }
    return ListedAsk::GiveUp;
}

// A listed yes was just dropped. A window or a helper job stays. Otherwise the hand flag
// comes off, and a party with no real player is left.
enum class ListedYes : std::uint8_t
{
    Drop = 0,
    ClearHand,
    LeaveParty,
};

inline auto listedYes(const bool windowOpen, const bool taken, const bool inParty, const bool realPlayer) -> ListedYes
{
    if (windowOpen || taken)
    {
        return ListedYes::Drop;
    }
    if (inParty && !realPlayer)
    {
        return ListedYes::LeaveParty;
    }
    return ListedYes::ClearHand;
}

} // namespace bots::askskip
