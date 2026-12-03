//
// Help and quest lines that must not fall through to the "help me" attack.
// No server types: tests/orders_test.cc compiles this on its own. parse() in
// bot_orders.cpp is the attack fallback. noteHuntChat uses the same list so a
// party request is offered to hunt help before that fallback.
//

#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace bots
{

// Whole phrase, so "help me do" is not "help me don't" and "lfh" is not the middle of a word.
inline auto orderHelpPhrase(const std::string& text, const std::string_view phrase) -> bool
{
    for (auto at = text.find(phrase); at != std::string::npos; at = text.find(phrase, at + 1))
    {
        const bool startOk = at == 0 || std::isalpha(static_cast<unsigned char>(text[at - 1])) == 0;
        const auto end     = at + phrase.size();
        const bool endOk   = end >= text.size() || std::isalpha(static_cast<unsigned char>(text[end])) == 0;
        if (startOk && endOk)
        {
            return true;
        }
    }
    return false;
}

// Hunt-help phrases (bot_hunthelp.cpp helpIntent) plus the quest and escort forms that list does not
// spell out: "help me camp / farm / get to / find / do". "help me" alone is not one of these.
// "someone help me" is still that attack. "someone help on the nm" is a request.
inline auto orderHelpRequest(const std::string& text) -> bool
{
    std::string line;
    line.resize(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        line[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));
    }
    static constexpr std::string_view keys[] = {
        "help farm",    "help me farm", "help with",    "help me with",
        "help killing", "help kill",    "help me kill", "need help",
        "lf help",      "lfh",          "looking for help", "help on",
        "help camp",    "help me camp", "help me get to",
        "help me find", "help find",    "help me do",
    };
    for (const auto phrase : keys)
    {
        if (orderHelpPhrase(line, phrase))
        {
            return true;
        }
    }
    static constexpr std::string_view callers[] = {
        "anyone help", "somebody help", "someone help", "anybody help",
    };
    bool caller = false;
    for (const auto phrase : callers)
    {
        if (orderHelpPhrase(line, phrase))
        {
            caller = true;
            break;
        }
    }
    if (!caller || orderHelpPhrase(line, "help me"))
    {
        return false;
    }
    return true;
}

} // namespace bots
