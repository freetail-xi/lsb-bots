#pragma once

// RAISE_KNOWN_FIX (default false). A bot promises a raise only when it can give one. "Can raise" used to be the job and the
// level: a white mage without the scroll walked to a dead player, stood there for two minutes and said "raising you".
// No server types: tests/raiseknown_test.cc compiles this header. bot_combat.cpp, bot_ai.cpp, bot_chat.cpp, bot_orders.cpp
// and bot_brain.cpp are the callers.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace bots::raiseknown
{

enum class Reach : std::uint8_t
{
    No,   // not learned, not at this level, or never enough MP
    Rest, // a rest away
    Now,
};

// scripts/effects/healing.lua: a tick every 10 seconds, nothing on the first, then 12 MP and one more each time.
inline constexpr auto restSeconds(const int missing) -> int
{
    int seconds = 0;
    int left    = missing;
    for (int gain = 12; left > 0; ++gain)
    {
        seconds = seconds == 0 ? 20 : seconds + 10;
        left -= gain;
    }
    return seconds;
}

// A dead bot waits 3 minutes for a raise (kRaiseWait), and a player hardly longer: the rest and the 15 second cast fit in.
inline constexpr int kSoonSeconds = 150;

struct Facts
{
    bool learned{}; // the spell itself, and the job and level allow it now
    bool silenced{};
    int  mp{};
    int  maxMp{};
    int  cost{};
};

inline constexpr auto reach(const Facts& f) -> Reach
{
    if (!f.learned || f.cost <= 0 || f.maxMp < f.cost)
    {
        return Reach::No;
    }
    if (f.mp >= f.cost)
    {
        return f.silenced ? Reach::Rest : Reach::Now;
    }
    return restSeconds(f.cost - f.mp) <= kSoonSeconds ? Reach::Rest : Reach::No;
}

// Whether a party line asks for a raise, once somebody is down. Whole words.
inline auto asks(const std::string_view line) -> bool
{
    std::string text = " ";
    for (const char c : line)
    {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) != 0)
        {
            text += static_cast<char>(std::tolower(u));
        }
        else if (c != '\'' && text.back() != ' ')
        {
            text += ' ';
        }
    }
    text += text.back() == ' ' ? "" : " ";
    const auto has = [&](const std::initializer_list<std::string_view> words)
    {
        for (const auto word : words)
        {
            if (text.find(" " + std::string(word) + " ") != std::string::npos)
            {
                return true;
            }
        }
        return false;
    };
    if (has({ "dont raise", "do not raise", "no raise", "not raise", "dont need a raise", "no rr", "thanks", "thank you", "ty", "thx", "for the raise", "got a raise", "got raise" }))
    {
        return false;
    }
    return has({ "raise", "rr", "res me", "rez me", "rez", "rez pls", "res pls", "res please" });
}

// A typed line goes to the raise answer: a real player asks, and a real player (the asker or another member) is down.
inline auto answers(const bool askerReal, const bool playerDown, const std::string_view line) -> bool
{
    return askerReal && playerDown && asks(line);
}

struct Raiser
{
    Reach reach{};
    int   rank{}; // the job's: 0 is a white mage
    float away{};
};

// One bot answers: who can cast now, then the better job, then the nearer. -1: nobody can.
inline auto pick(const std::vector<Raiser>& raisers) -> int
{
    int best = -1;
    for (std::size_t i = 0; i < raisers.size(); ++i)
    {
        const auto& r = raisers[i];
        if (r.reach == Reach::No)
        {
            continue;
        }
        if (best < 0)
        {
            best = static_cast<int>(i);
            continue;
        }
        const auto& b = raisers[static_cast<std::size_t>(best)];
        if (r.reach > b.reach || (r.reach == b.reach && (r.rank < b.rank || (r.rank == b.rank && r.away < b.away))))
        {
            best = static_cast<int>(i);
        }
    }
    return best;
}

inline auto willRaise(const Reach reach, const std::string& name, const bool fighting = false) -> std::string
{
    return reach == Reach::Now ? "raising " + name + (fighting ? " after this fight" : "") : "raising " + name + " soon, resting for the MP first";
}

// The only raiser is busy with another player.
inline auto nextInLine(const std::string& first, const std::string& name) -> std::string
{
    return "raising " + first + " first, then " + name;
}

inline auto gaveUpLine(const std::string& name) -> std::string
{
    return "sorry " + name + ", I couldn't get the raise off. say raise and I'll try again, or go back to your home point";
}

inline auto enoughLine(const std::string& name) -> std::string
{
    return name + ", I've tried that a few times now. give me some minutes, or go back to your home point";
}

// ---- One bot's raise of one body ----
inline constexpr int          kBrokenMax  = 3;                // interrupted casts, then it is given up
inline constexpr int          kOffersMax  = 3;                // finished ones: a player who declines is not asked for ever
inline constexpr std::int64_t kRetryMs    = 10'000;           // after an interrupted cast
inline constexpr std::int64_t kOfferMs    = 2LL * 60 * 1000;  // after a finished one
inline constexpr std::int64_t kReachMs    = 2LL * 60 * 1000;  // to get there and start a cast
inline constexpr std::int64_t kEpisodeMs  = 30'000;           // not looked at this long (a fight, a raise taken): it starts over

inline constexpr int          kAsksMax    = 5;                // requests that restart it, in kForgetMs
inline constexpr std::int64_t kForgetMs   = 10LL * 60 * 1000;

struct Attempt
{
    std::int64_t seen{};
    std::int64_t since{}; // the last start or cast
    std::int64_t next{};  // no cast before this
    int          broken{};
    int          offers{};
    bool         casting{};
    bool         gaveUp{};
    int          asked{};      // requests that brought it back, since askedSince
    std::int64_t askedSince{};
};

enum class Step : std::uint8_t
{
    Go,     // walk there, and cast
    Stay,   // beside the body, a few seconds
    Leave,  // offered and not taken: later, others first
    GiveUp, // now: say so
    Done,   // given up and said
};

inline constexpr auto step(Attempt& a, const std::int64_t now) -> Step
{
    if (a.seen == 0 || now - a.seen > kEpisodeMs)
    {
        // The raise menu also hides a body. What was offered, and how often it was asked back, outlives it (raised: the row goes).
        const auto old = a;
        a              = {};
        a.asked        = old.asked;
        a.askedSince   = old.askedSince;
        if (old.offers > 0 && now - old.next < kForgetMs)
        {
            a.offers = old.offers;
            a.next   = old.next;
        }
        a.since = std::max(now, a.next);
    }
    a.seen = now;
    if (a.gaveUp || a.offers >= kOffersMax)
    {
        return Step::Done;
    }
    if (a.broken >= kBrokenMax || now - a.since > kReachMs)
    {
        a.gaveUp = true;
        return Step::GiveUp;
    }
    if (now < a.next)
    {
        return a.next - now > kRetryMs ? Step::Leave : Step::Stay;
    }
    return Step::Go;
}

// The player asks again. True: "raising X" is the truth, and a fresh offer starts if the last one was turned down or given up.
// False: brought back kAsksMax times in ten minutes already. A request during a try changes nothing, so it cannot clear the count
// of interrupted casts.
inline constexpr auto askAgain(Attempt& a, const std::int64_t now) -> bool
{
    const bool stopped = a.gaveUp || a.offers >= kOffersMax || (a.offers > 0 && now < a.next);
    if (a.seen == 0 || a.casting || !stopped)
    {
        return true;
    }
    if (now - a.askedSince > kForgetMs)
    {
        a.asked      = 0;
        a.askedSince = now;
    }
    if (a.asked >= kAsksMax)
    {
        return false;
    }
    ++a.asked;
    a.gaveUp = false;
    a.broken = 0;
    a.offers = 0;
    a.next   = now;
    a.since  = now;
    a.seen   = now;
    return true;
}

inline constexpr void castStarted(Attempt& a, const std::int64_t now)
{
    a.casting = true;
    a.since   = now;
}

// finished: the server put Raise on recast, which it never does for an interrupted cast.
inline constexpr void castEnded(Attempt& a, const std::int64_t now, const bool finished)
{
    a.casting = false;
    if (finished)
    {
        a.broken = 0;
        ++a.offers;
        a.next  = now + kOfferMs;
        a.since = a.next;
        return;
    }
    ++a.broken;
    a.next  = now + kRetryMs;
    a.since = now;
}

// player: a real player in the party who knows Raise, if there is one.
inline auto nobodyCan(const std::string& player) -> std::string
{
    if (!player.empty())
    {
        return "sorry, none of us bots can raise. " + player + " knows it";
    }
    return "sorry, none of us can raise. a healer nearby might if you shout, or go back to your home point";
}

} // namespace bots::raiseknown
