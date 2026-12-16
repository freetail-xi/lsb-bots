//
// Subjob quest: level first, then ask a player, then the preferred-zone farm.
// No server types. tests/subjob_test.cc compiles this on its own.
//
// SUBJOB_LEVEL_FIRST (default false). A solo bot under SUBJOB_SOLO_LEVEL whose step item has no source it can
// take now (the drop cons above Even Match, or there is no walk) drops the errand and levels. At the solo
// level a Tough drop is taken. A helper who said yes, or the switch off, keeps the old walk.
//

#pragma once

#include "bot_join_words.h"
#include "bot_order_help.h"
#include "bot_quest_group.h"
#include "bot_shard.h"

#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

namespace bots::subjob
{

enum class Take : std::uint8_t
{
    Now = 0,    // walk the step as before
    LevelFirst, // drop it and level
    SoloNow,    // at the solo level: farm a Tough-or-easier drop the even-only rule would skip
};

// con is CheckMob (Even Match 4, Tough 5, Very Tough 6). 0: no living drop. hasPath: a source this bot can
// walk to. helperYes: a real player agreed to come (the solo refusal does not apply). Switch off: Now.
inline auto take(const bool on, const int level, const int soloLevel, const std::uint8_t con, const bool hasPath, const bool helperYes) -> Take
{
    if (!on || helperYes)
    {
        return Take::Now;
    }
    int solo = soloLevel;
    if (solo < 1)
    {
        solo = 1;
    }
    if (!hasPath)
    {
        if (level < solo)
        {
            return Take::LevelFirst;
        }
        return Take::Now;
    }
    if (con > questgroup::kEvenMatch && level < solo)
    {
        return Take::LevelFirst;
    }
    if (level >= solo && con > 0 && con <= questgroup::kTough)
    {
        return Take::SoloNow;
    }
    return Take::Now;
}

// SUBJOB_ROUTE_FIX (default false). Off: every candidate stays, which is the old rank (a living
// drop in a far zone can beat a down spawn in the quest zone). On: the quest zone and where the
// bot stands stay. Another zone stays when the on-foot walk fits the hop cap, whether or not the
// quest zone has a spawn. Past that cap is the Pashhow walk, and it is dropped.
// preferExists is the quest-zone spawn this bot can take (the con check already applied). It does
// not drop a walk that fits the hop cap.
inline auto farmKept(const bool routeFix, const bool prefer, const bool here, const bool preferExists, const bool withinCap) -> bool
{
    if (!routeFix || prefer || here)
    {
        return true;
    }
    if (withinCap)
    {
        return true;
    }
    (void)preferExists;
    return false;
}

// preferAny counts a quest-zone spawn only when the even-only / allow-tough check would keep it.
// A Tough spawn in the quest zone must not hide an Even Match drop of the same item.
inline auto preferCandidate(const bool prefer, const bool conKnown, const std::uint8_t con, const bool evenOnly, const bool allowTough) -> bool
{
    if (!prefer)
    {
        return false;
    }
    if (evenOnly && conKnown && con > questgroup::kEvenMatch && !(allowTough && con <= questgroup::kTough))
    {
        return false;
    }
    return true;
}

// The goTo "no path" yield is only an unfinished farm leg. A turn-in the bot can already carry
// falls through to the old stop, and the hop window on subjobNext stays.
inline auto farmPathYields(const bool farmLeg, const std::uint16_t item, const bool holding) -> bool
{
    return farmLeg && item != 0 && !holding;
}

// Level-first yields on a farm mob above Even Match while this bot is alone and under the solo
// level. SAFE_SOLO_PICKS and RUNNER_FARM_EVEN_ONLY do not have to be on. con 0 is not a judgment.
inline auto yieldsAboveEven(const bool on, const bool alone, const int level, const int soloLevel, const std::uint8_t con) -> bool
{
    if (!on || !alone || con == 0)
    {
        return false;
    }
    int solo = soloLevel;
    if (solo < 1)
    {
        solo = 1;
    }
    if (level >= solo)
    {
        return false;
    }
    return con > questgroup::kEvenMatch;
}

// A down spawn under level-first is judged by its highest level, including when minLevel is not
// above the bot. At the solo level, and with the switch off, the old minLevel check stays.
inline auto downSpawnUsesMax(const bool on, const int level, const int soloLevel) -> bool
{
    if (!on)
    {
        return false;
    }
    int solo = soloLevel;
    if (solo < 1)
    {
        solo = 1;
    }
    return level < solo;
}

// A farm spot is a path. Being past one on-foot cap is not "no path"; goTo reports a real failure.
inline auto sourceHasPath(const bool hasSpot) -> bool
{
    return hasSpot;
}

// The asked player back on the member list resumes the farm. Off that list, kPlayerGoneGrace
// has to run out before the ask is "left".
enum class HelperGap : std::uint8_t
{
    Here = 0,
    Wait,
    Left,
};

inline auto helperGap(const bool inParty, const bool graceOver) -> HelperGap
{
    if (inParty)
    {
        return HelperGap::Here;
    }
    if (!graceOver)
    {
        return HelperGap::Wait;
    }
    return HelperGap::Left;
}

// SUBJOB_ASK_HELP turned off mid-ask forgets the open ask. Nothing is polled and no invite goes out.
inline auto forgetAsk(const bool askHelpOn, const bool openAsk) -> bool
{
    return !askHelpOn && openAsk;
}

// SUBJOB_ASK_HELP (default false). One tell to one real player, then the reply.
// Skip: the switch is off, nobody is there, they are not in this zone or region, they are fighting or in a
// cutscene, someone already asked them, the 2 hour cooldown is still up, or this bot already asked for this step.
enum class Ask : std::uint8_t
{
    Skip = 0,
    Send,
};

inline auto mayAsk(const bool on, const bool online, const bool near, const bool combat, const bool inEvent, const bool openAsk, const bool onCooldown, const bool askedStep) -> Ask
{
    if (!on || !online || !near || combat || inEvent || openAsk || onCooldown || askedStep)
    {
        return Ask::Skip;
    }
    return Ask::Send;
}

// What a reply line means. Wait: not an answer yet. No is the decline list (bot_shard.h). Yes is a short
// agreement, a join phrase (bot_join_words.h), or an order / hunt-help phrase (bot_order_help.h).
enum class HeardReply : std::uint8_t
{
    Wait = 0,
    Yes,
    No,
};

inline auto shortAgree(const std::string& lower) -> bool
{
    if (lower.size() > 48)
    {
        return false;
    }
    static constexpr std::string_view words[] = {
        "yes", "yeah", "yep", "yup", "yea", "ya", "sure", "ok", "okay",
    };
    std::size_t i = 0;
    while (i < lower.size())
    {
        while (i < lower.size() && !std::isalnum(static_cast<unsigned char>(lower[i])) && lower[i] != '\'')
        {
            ++i;
        }
        const auto start = i;
        while (i < lower.size() && (std::isalnum(static_cast<unsigned char>(lower[i])) || lower[i] == '\''))
        {
            ++i;
        }
        if (start == i)
        {
            break;
        }
        const auto word = std::string_view(lower).substr(start, i - start);
        auto       agree = false;
        for (const auto one : words)
        {
            if (word == one)
            {
                agree = true;
                break;
            }
        }
        if (!agree)
        {
            continue;
        }
        // "not ok" and "no yeah" are not an agreement. The word before this one decides.
        std::size_t j = start;
        while (j > 0 && (std::isalnum(static_cast<unsigned char>(lower[j - 1])) || lower[j - 1] == '\''))
        {
            --j;
        }
        while (j > 0 && !std::isalnum(static_cast<unsigned char>(lower[j - 1])) && lower[j - 1] != '\'')
        {
            --j;
        }
        const auto prevEnd = j;
        while (j > 0 && (std::isalnum(static_cast<unsigned char>(lower[j - 1])) || lower[j - 1] == '\''))
        {
            --j;
        }
        const auto prev = std::string_view(lower).substr(j, prevEnd - j);
        if (prev == "not" || prev == "no" || prev == "never" || prev == "dont" || prev == "don't")
        {
            continue;
        }
        return true;
    }
    return false;
}

inline auto heardReply(const std::string& text) -> HeardReply
{
    std::string lower = text;
    for (auto& c : lower)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    // "no" sits inside these, and the decline list would read them as a refusal.
    if (orderHelpPhrase(lower, "no problem") || orderHelpPhrase(lower, "no worries") || orderHelpPhrase(lower, "no prob"))
    {
        return HeardReply::Yes;
    }
    // "ok" sits inside these. A short agreement would read them as a yes.
    if (orderHelpPhrase(lower, "im ok") || orderHelpPhrase(lower, "i'm ok") || orderHelpPhrase(lower, "im good") || orderHelpPhrase(lower, "i'm good"))
    {
        return HeardReply::No;
    }
    if (shard::isDecline(text))
    {
        return HeardReply::No;
    }
    if (wantsParty(text) || orderHelpRequest(text) || shortAgree(lower))
    {
        return HeardReply::Yes;
    }
    if (orderHelpPhrase(lower, "i'll help") || orderHelpPhrase(lower, "ill help") || orderHelpPhrase(lower, "i will help"))
    {
        return HeardReply::Yes;
    }
    return HeardReply::Wait;
}

// Joined wins. A no, the player leaving, or 3 minutes of silence sends the bot off to level.
// A yes with none of those keeps waiting for the party.
inline auto askOutcome(const HeardReply heard, const bool silence, const bool left, const bool joined) -> HeardReply
{
    if (joined)
    {
        return HeardReply::Yes;
    }
    if (left || heard == HeardReply::No)
    {
        return HeardReply::No;
    }
    if (heard == HeardReply::Yes)
    {
        return HeardReply::Yes;
    }
    if (silence)
    {
        return HeardReply::No;
    }
    return HeardReply::Wait;
}

} // namespace bots::subjob
