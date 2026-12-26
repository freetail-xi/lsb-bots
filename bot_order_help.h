//
// Help and quest lines that must not fall through to the "help me" attack.
// No server types: tests/orders_test.cc compiles this on its own. parse() in
// bot_orders.cpp is the attack fallback. noteHuntChat uses the same list so a
// party request is offered to hunt help before that fallback.
//

#pragma once

#include "bot_hunthelp_fix.h"

#include <cctype>
#include <string>
#include <string_view>

namespace bots
{

// A letter, digit, or apostrophe. "lfh2" and "help me do'nt" stay inside the word.
inline auto orderHelpWordChar(const unsigned char c) -> bool
{
    return std::isalnum(c) != 0 || c == '\'';
}

// Whole phrase, so "help me do" is not "help me don't" and "lfh" is not the middle of a word.
inline auto orderHelpPhrase(const std::string& text, const std::string_view phrase) -> bool
{
    for (auto at = text.find(phrase); at != std::string::npos; at = text.find(phrase, at + 1))
    {
        const bool startOk = at == 0 || !orderHelpWordChar(static_cast<unsigned char>(text[at - 1]));
        const auto end     = at + phrase.size();
        const bool endOk   = end >= text.size() || !orderHelpWordChar(static_cast<unsigned char>(text[end]));
        if (startOk && endOk)
        {
            return true;
        }
    }
    return false;
}

// The mob already on the party: "it", "this mob", "this one". Not a quest or a named hunt.
inline auto orderHelpMobWord(const std::string_view word) -> bool
{
    static constexpr std::string_view words[] = {
        "it", "this", "that", "him", "her", "them", "mob", "one", "guy", "thing",
        "please", "plz", "pls", "the", "a", "an", "all", "now",
        // Fillers and plurals players add to a fight call.
        "guys", "guy", "these", "those", "ones", "mobs", "things", "quick", "fast", "lol", "too", "here",
        "already", "asap", "pl0x", "plox", "ty", "thanks", "thx", "me", "us",
    };
    for (const auto known : words)
    {
        if (word == known)
        {
            return true;
        }
    }
    return false;
}

// True when every whole-phrase hit is only that current mob (or has no words after it).
// False when the phrase is absent, or any hit names a hunt or a quest.
inline auto orderHelpOnlyMob(const std::string& line, const std::string_view phrase) -> bool
{
    bool matched = false;
    for (auto at = line.find(phrase); at != std::string::npos; at = line.find(phrase, at + 1))
    {
        const bool startOk = at == 0 || !orderHelpWordChar(static_cast<unsigned char>(line[at - 1]));
        const auto end     = at + phrase.size();
        const bool endOk   = end >= line.size() || !orderHelpWordChar(static_cast<unsigned char>(line[end]));
        if (!startOk || !endOk)
        {
            continue;
        }
        matched = true;
        // Only this sentence: "help me kill it! we need to do the Ruby quest after" is still the fight.
        for (std::size_t i = end; i < line.size();)
        {
            while (i < line.size() && !orderHelpWordChar(static_cast<unsigned char>(line[i])))
            {
                if (line[i] == '.' || line[i] == '!' || line[i] == '?' || line[i] == ';')
                {
                    i = line.size();
                    break;
                }
                ++i;
            }
            if (i >= line.size())
            {
                break;
            }
            auto j = i;
            while (j < line.size() && orderHelpWordChar(static_cast<unsigned char>(line[j])))
            {
                ++j;
            }
            if (!orderHelpMobWord(std::string_view(line).substr(i, j - i)))
            {
                return false;
            }
            i = j;
        }
    }
    return matched;
}

// "can someone help me?" and "anyone able to help me here" are the fight in front of them.
// A hunt or an NM after that phrase is a request. lf help / up for helping me hunt still is.
inline auto orderHelpBareAssist(const std::string& line) -> bool
{
    const bool can  = orderHelpPhrase(line, "can someone help");
    const bool able = orderHelpPhrase(line, "able to help");
    if (!can && !able)
    {
        return false;
    }
    if (can && !orderHelpOnlyMob(line, "can someone help"))
    {
        return false;
    }
    if (able && !orderHelpOnlyMob(line, "able to help"))
    {
        return false;
    }
    if (orderHelpPhrase(line, "lf help") || orderHelpPhrase(line, "lfhelp") || orderHelpPhrase(line, "up for helping") ||
        orderHelpPhrase(line, "up for to help") || orderHelpPhrase(line, "helping me hunt") || orderHelpPhrase(line, "helping me camp"))
    {
        return false;
    }
    if (orderHelpPhrase(line, "helping me kill") && !orderHelpOnlyMob(line, "helping me kill"))
    {
        return false;
    }
    if (orderHelpPhrase(line, "helping me with") && !orderHelpOnlyMob(line, "helping me with"))
    {
        return false;
    }
    return true;
}

// "help me kill it" and "helping me kill it": the fight already in front of them, not a hunt.
inline auto orderHelpFightPlea(const std::string& line) -> bool
{
    if (orderHelpPhrase(line, "help me kill") && orderHelpOnlyMob(line, "help me kill"))
    {
        return true;
    }
    if (orderHelpPhrase(line, "help me with") && orderHelpOnlyMob(line, "help me with"))
    {
        return true;
    }
    if (orderHelpPhrase(line, "helping me kill") && orderHelpOnlyMob(line, "helping me kill"))
    {
        return true;
    }
    if (orderHelpPhrase(line, "helping me with") && orderHelpOnlyMob(line, "helping me with"))
    {
        return true;
    }
    return false;
}

// Hunt-help phrases (bot_hunthelp.cpp helpIntent) plus the quest and escort forms that list does not
// spell out: "help me camp / farm / get to / find / do". "help me" alone is not one of these.
// "someone help me" is still that attack. "someone help on the nm" is a request.
// "help me kill it" and "help me with this mob" are the fight, not a hunt. "need help" beside
// "help me" is the same plea. A named tail ("the bats", "the Ruby quest") is still a request.
// huntWords is HUNTHELP_FIX: "help me hunt" / "help hunt" are requests too, as helpIntent has them with the
// switch on. Without it "invite me if you're going to help me hunt" was the "help me" attack. false: the old list.
inline auto orderHelpRequest(const std::string& text, const bool huntWords = false) -> bool
{
    std::string line;
    line.resize(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        line[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));
    }
    if (huntWords && (orderHelpPhrase(line, "help me hunt") || orderHelpPhrase(line, "help hunt")))
    {
        return true;
    }
    // "anyone up for helping me hunt" and the other gerund asks. A current-mob plea
    // ("can someone help me kill it", "helping me kill it") stays the attack. So does
    // "can someone help me?" and "able to help me here": those need a hunt or an NM after them.
    // Switch off: the old list.
    if (huntWords && huntExtraAsk(line) && !orderHelpFightPlea(line) && !orderHelpBareAssist(line))
    {
        return true;
    }
    // A current-mob tail stays an attack. A hunt or quest name does not.
    if (orderHelpPhrase(line, "help me kill") && !orderHelpOnlyMob(line, "help me kill"))
    {
        return true;
    }
    if (orderHelpPhrase(line, "help me with") && !orderHelpOnlyMob(line, "help me with"))
    {
        return true;
    }
    static constexpr std::string_view keys[] = {
        "help farm",    "help me farm", "help with",
        "help killing", "help kill",
        "lf help",      "lfh",          "looking for help",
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
    // On their own these are hunt asks. Next to "help me" they are urgency, unless "help on"
    // names something other than the mob already being fought.
    if (orderHelpPhrase(line, "need help") && !orderHelpPhrase(line, "help me"))
    {
        return true;
    }
    if (orderHelpPhrase(line, "help on") && !(orderHelpPhrase(line, "help me") && orderHelpOnlyMob(line, "help on")))
    {
        return true;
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
