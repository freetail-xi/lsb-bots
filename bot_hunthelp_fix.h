#pragma once

// HUNTHELP_FIX: NM name matching and the follow-camp pull decision.
// No server types. tests/hunt_fix_test.cc compiles this header on its own.
// Off, nothing here is called.

#include <array>
#include <cctype>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

inline constexpr float kHuntFollowPull = 100.0f; // pull()'s furthest reach; a longer leash does not go past it

struct HuntNmView
{
    std::string_view name;
    std::uint16_t    zone{};
};

enum class HuntNmKind : std::uint8_t
{
    None,
    One,
    Ask, // more than one name still matches: the caller asks, and does not guess
};

struct HuntNmMatch
{
    HuntNmKind  kind{ HuntNmKind::None };
    int         index{ -1 };
    std::string ask;
};

enum class HuntPullBlock : std::uint8_t
{
    None,  // something of that family can be pulled
    Range, // none close enough, or none free
    Con,   // some are close, and every one is outside the level window
};

struct HuntFollowPlan
{
    bool        place{}; // set the camp on the player and name the helper as puller
    bool        claim{}; // "camp set here" / "on it" would be true
    std::string say;     // the line when claim is false
};

// Letters only, lower case. Hyphens, apostrophes and spaces drop out, so the names compare as one word.
inline auto huntFixFold(const std::string_view text) -> std::string
{
    std::string out;
    out.reserve(text.size());
    for (const unsigned char c : text)
    {
        if (std::isalpha(c) != 0)
        {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    return out;
}

// Edit distance, or cap + 1 when the strings are farther apart than cap.
inline auto huntFixDistance(std::string_view left, std::string_view right, const int cap) -> int
{
    if (left.size() > right.size())
    {
        const auto swap = left;
        left            = right;
        right           = swap;
    }
    const auto gap = static_cast<int>(right.size() - left.size());
    if (gap > cap || right.size() > 48)
    {
        return cap + 1;
    }
    std::array<int, 49> prev{};
    std::array<int, 49> cur{};
    const auto          rows = static_cast<int>(left.size());
    const auto          cols = static_cast<int>(right.size());
    for (int col = 0; col <= cols; ++col)
    {
        prev[static_cast<std::size_t>(col)] = col;
    }
    for (int row = 1; row <= rows; ++row)
    {
        cur[0] = row;
        for (int col = 1; col <= cols; ++col)
        {
            auto cost = 1;
            if (left[static_cast<std::size_t>(row - 1)] == right[static_cast<std::size_t>(col - 1)])
            {
                cost = 0;
            }
            auto       best = prev[static_cast<std::size_t>(col)] + 1;
            const auto ins  = cur[static_cast<std::size_t>(col - 1)] + 1;
            const auto sub  = prev[static_cast<std::size_t>(col - 1)] + cost;
            if (ins < best)
            {
                best = ins;
            }
            if (sub < best)
            {
                best = sub;
            }
            cur[static_cast<std::size_t>(col)] = best;
        }
        prev = cur;
    }
    return prev[static_cast<std::size_t>(cols)];
}

inline auto huntFixCap(const std::size_t nameLen) -> int
{
    if (nameLen >= 10)
    {
        return 2;
    }
    if (nameLen >= 6)
    {
        return 1;
    }
    return 0;
}

inline auto huntFollowReach(const float leeway) -> float
{
    if (leeway < kHuntFollowPull)
    {
        return leeway;
    }
    return kHuntFollowPull;
}

inline auto huntFollowSay(const std::string_view family, const HuntPullBlock block) -> std::string
{
    if (block == HuntPullBlock::None)
    {
        return {};
    }
    if (family.empty())
    {
        if (block == HuntPullBlock::Con)
        {
            return "nothing in our level window";
        }
        return "nothing in range";
    }
    const auto name = std::string(family);
    if (block == HuntPullBlock::Con)
    {
        return name + " is outside the level window";
    }
    return "no " + name + " in range";
}

inline auto huntFollowPlan(const HuntPullBlock block, const std::string_view family) -> HuntFollowPlan
{
    if (block == HuntPullBlock::None)
    {
        HuntFollowPlan plan;
        plan.place = true;
        plan.claim = true;
        return plan;
    }
    HuntFollowPlan plan;
    plan.say = huntFollowSay(family, block);
    return plan;
}

// A follow-camp leader standing in another zone does not stall the pull. A zoning member has no zone, so this is false
// and the away hold still applies. Switch off: always false (the old getZone() compare is the whole check).
inline auto followLeaderSkipsAway(const bool fixOn, const bool followCamp, const bool memberHasZone, const bool selfHasZone, const bool isLeader) -> bool
{
    return fixOn && followCamp && memberHasZone && selfHasZone && isLeader;
}

// Switch on and no zone: zoning. The follow-leader skip must not drop the away hold. Switch off: false.
// The hold itself stays getZone() != getZone(), so a matching destination is unchanged.
inline auto zoningMemberIsAway(const bool fixOn, const bool memberHasZone) -> bool
{
    return fixOn && !memberHasZone;
}

// "Kost pull" names someone else. The follow camp ends; followCamp and followReach do not move to the new puller.
inline auto followCampEndsOnNewPuller(const bool followCamp, const std::uint32_t currentPuller, const std::uint32_t namedPuller) -> bool
{
    return followCamp && namedPuller != currentPuller;
}

// The line names this helper, or they are the only bot in the party.
inline auto orderAddressesFollowHelper(const bool onlyBot, const bool namesHelper) -> bool
{
    return onlyBot || namesHelper;
}

// "still on the way" while the helper is zoning, and only when the order was for them. Anything else passes through.
inline auto absentHelperHoldsOrder(const bool helperPresent, const bool addressed) -> bool
{
    return !helperPresent && addressed;
}

// A "which NM?" question stays in heard. Only a switch onto that NM takes the line.
inline auto followNmTakesHeard(const bool switched) -> bool
{
    return switched;
}

// "follow me" breaks the camp only when the helper is in the player's party.
inline auto followOrderBreaksCamp(const bool sameParty) -> bool
{
    return sameParty;
}

// "stopped pulling" only when this helper was the one pulling.
inline auto stopPullClaimsStopped(const bool wasPuller) -> bool
{
    return wasPuller;
}

// The followed player against the camp. Missing, another zone, or past the drift: hold. The puller is not the anchor.
inline auto followPlayerAway(const bool playerPresent, const bool sameZone, const float away, const float drift) -> bool
{
    if (!playerPresent || !sameZone)
    {
        return true;
    }
    return away > drift;
}

namespace
{

inline auto huntFixFiller(const std::string_view word) -> bool
{
    static constexpr std::string_view words[] = {
        "the",     "and",     "for",      "you",     "can",    "are",     "not",     "but",      "camp",    "hunt",    "pull",   "help",     "with",
        "this",    "that",    "only",     "just",    "here",   "from",    "have",    "been",     "they",    "them",    "your",   "our",      "was",
        "were",    "will",    "what",     "when",    "where",  "who",     "how",     "why",      "pls",     "please",  "lets",   "let",      "need",
        "now",     "kill",    "killing",  "farm",    "farming","mob",     "mobs",    "monster",  "monsters","someone", "anyone","anybody", "looking",
        "out",     "all",     "some",     "were",     "one",     "use",     "nuke",    "taxi",     "ship",    "shit",    "unit",
        "mages",   "mines",   "bash",     "wts",     "loo",    "ser",     "ttt",     "ccc",      "me",      "my",      "it",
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

inline auto huntFixWords(const std::string_view text) -> std::vector<std::string>
{
    std::vector<std::string> words;
    std::string              word;
    for (const unsigned char c : text)
    {
        if (std::isalpha(c) != 0)
        {
            word.push_back(static_cast<char>(std::tolower(c)));
            continue;
        }
        if (!word.empty())
        {
            words.push_back(std::move(word));
            word.clear();
        }
    }
    if (!word.empty())
    {
        words.push_back(std::move(word));
    }
    if (words.size() > 24)
    {
        words.resize(24);
    }
    return words;
}

inline auto huntFixInitials(const std::string_view name) -> std::string
{
    std::string out;
    bool        start = true;
    for (const unsigned char c : name)
    {
        if (std::isalpha(c) == 0)
        {
            start = true;
            continue;
        }
        if (start)
        {
            out.push_back(static_cast<char>(std::tolower(c)));
            start = false;
        }
    }
    return out;
}

struct HuntFolded
{
    std::string key;
    std::string initials;
    int         cap{};
};

inline auto huntFixPrepare(const std::span<const HuntNmView> nms) -> std::vector<HuntFolded>
{
    std::vector<HuntFolded> out;
    out.reserve(nms.size());
    for (const auto& nm : nms)
    {
        HuntFolded row;
        row.key      = huntFixFold(nm.name);
        row.initials = huntFixInitials(nm.name);
        row.cap      = huntFixCap(row.key.size());
        out.push_back(std::move(row));
    }
    return out;
}

inline auto huntNmAsk(const std::vector<std::string_view>& names) -> std::string
{
    std::string line = "which, ";
    auto n = names.size();
    if (n > 3)
    {
        n = 3;
    }
    for (std::size_t i = 0; i < n; ++i)
    {
        if (i > 0)
        {
            if (i + 1 == n)
            {
                line += " or ";
            }
            else
            {
                line += ", ";
            }
        }
        line.append(names[i]);
    }
    line.push_back('?');
    return line;
}

inline auto huntNmFromHits(const std::vector<int>& hits, const std::span<const HuntNmView> nms) -> HuntNmMatch
{
    if (hits.empty())
    {
        return {};
    }
    if (hits.size() == 1)
    {
        HuntNmMatch match;
        match.kind  = HuntNmKind::One;
        match.index = hits.front();
        return match;
    }
    HuntNmMatch match;
    match.kind = HuntNmKind::Ask;
    std::vector<std::string_view> names;
    for (const auto index : hits)
    {
        if (names.size() == 3)
        {
            break;
        }
        if (index >= 0 && static_cast<std::size_t>(index) < nms.size())
        {
            names.push_back(nms[static_cast<std::size_t>(index)].name);
        }
    }
    match.ask = huntNmAsk(names);
    return match;
}

// The 235 names are folded once per table. A different span (the tests) folds again.
inline auto huntFoldedRows(const std::span<const HuntNmView> nms) -> const std::vector<HuntFolded>&
{
    static const HuntNmView*       data = nullptr;
    static std::size_t             size = 0;
    static std::vector<HuntFolded> rows;
    if (data != nms.data() || size != nms.size())
    {
        data = nms.data();
        size = nms.size();
        rows = huntFixPrepare(nms);
    }
    return rows;
}

enum class HuntNamePass : std::uint8_t
{
    Exact,    // distance 0
    Fuzzy,    // a typo, within the name's cap
    FuzzyFar, // a typo in some other zone, and only within len/5
};

struct HuntBest
{
    int         dist{ 99 };
    std::string key;
};

inline auto huntWindowSkipped(const std::vector<std::string>& words, const std::size_t start, const std::size_t len, const std::string_view key) -> bool
{
    if (key.size() < 3)
    {
        return true;
    }
    for (std::size_t i = 0; i < len; ++i)
    {
        if (!huntFixFiller(words[start + i]))
        {
            return false;
        }
    }
    return true;
}

// A tie whose matched span contains another keeps the longer name. "King Behemoth" is not a question.
inline auto huntNmPreferLonger(const std::vector<HuntBest>& best, const std::span<const HuntNmView> nms) -> HuntNmMatch
{
    int least = 99;
    for (const auto& row : best)
    {
        if (row.dist < least)
        {
            least = row.dist;
        }
    }
    if (least > 2)
    {
        return {};
    }
    std::vector<int> hits;
    for (std::size_t i = 0; i < best.size(); ++i)
    {
        if (best[i].dist != least)
        {
            continue;
        }
        bool inside = false;
        for (std::size_t j = 0; j < best.size(); ++j)
        {
            if (i == j || best[j].dist != least)
            {
                continue;
            }
            if (best[j].key.size() > best[i].key.size() && best[j].key.find(best[i].key) != std::string::npos)
            {
                inside = true;
                break;
            }
        }
        if (!inside)
        {
            hits.push_back(static_cast<int>(i));
        }
    }
    return huntNmFromHits(hits, nms);
}

inline auto huntNmByName(const std::vector<std::string>& words, const std::span<const HuntNmView> nms, const std::vector<HuntFolded>& folded, const std::uint16_t zone,
                         const bool zoneOnly, const HuntNamePass pass) -> HuntNmMatch
{
    std::vector<HuntBest> best(nms.size());
    const auto            wordCount = words.size();
    auto                  windows   = wordCount;
    if (windows > 8)
    {
        windows = 8;
    }
    for (std::size_t len = 1; len <= windows; ++len)
    {
        for (std::size_t start = 0; start + len <= wordCount; ++start)
        {
            std::string key;
            for (std::size_t i = 0; i < len; ++i)
            {
                key += words[start + i];
            }
            if (huntWindowSkipped(words, start, len, key))
            {
                continue;
            }
            for (std::size_t i = 0; i < nms.size(); ++i)
            {
                if (zoneOnly && nms[i].zone != zone)
                {
                    continue;
                }
                const auto& row = folded[i];
                if (row.key.empty())
                {
                    continue;
                }
                std::size_t gap = 0;
                if (key.size() > row.key.size())
                {
                    gap = key.size() - row.key.size();
                }
                else
                {
                    gap = row.key.size() - key.size();
                }
                auto limit = row.cap;
                if (pass == HuntNamePass::FuzzyFar)
                {
                    const auto far = static_cast<int>(row.key.size() / 5);
                    if (far < limit)
                    {
                        limit = far;
                    }
                }
                if (static_cast<int>(gap) > limit)
                {
                    continue;
                }
                const auto dist = huntFixDistance(key, row.key, limit);
                if (pass == HuntNamePass::Exact)
                {
                    if (dist != 0)
                    {
                        continue;
                    }
                }
                else if (dist == 0 || dist > limit)
                {
                    continue;
                }
                auto& have = best[i];
                if (dist < have.dist || (dist == have.dist && key.size() > have.key.size()))
                {
                    have.dist = dist;
                    have.key  = key;
                }
            }
        }
    }
    return huntNmPreferLonger(best, nms);
}

inline auto huntNmByInitials(const std::vector<std::string>& words, const std::span<const HuntNmView> nms, const std::vector<HuntFolded>& folded, const std::uint16_t zone)
    -> HuntNmMatch
{
    if (zone == 0)
    {
        return {};
    }
    bool cue = false;
    for (const auto& word : words)
    {
        if (word == "camp" || word == "camping" || word == "camps" || word == "nm" || word == "nms" || word == "notorious")
        {
            cue = true;
            break;
        }
    }
    const auto least = cue ? std::size_t{ 3 } : std::size_t{ 4 };
    std::vector<int> hits;
    for (const auto& word : words)
    {
        if (word.size() < least || huntFixFiller(word))
        {
            continue;
        }
        for (std::size_t i = 0; i < nms.size(); ++i)
        {
            if (nms[i].zone != zone || folded[i].initials.size() < least || folded[i].initials != word)
            {
                continue;
            }
            bool seen = false;
            for (const auto have : hits)
            {
                if (have == static_cast<int>(i))
                {
                    seen = true;
                    break;
                }
            }
            if (!seen)
            {
                hits.push_back(static_cast<int>(i));
            }
        }
    }
    return huntNmFromHits(hits, nms);
}

} // namespace

// Exact in the owner's zone, exact anywhere, a typo in the owner's zone, then initials there.
// A typo in some other zone only when the distance is within a fifth of the name.
// Two names at the same distance ask, unless one matched span contains the other: the longer wins.
inline auto huntNmMatch(const std::string_view line, const std::uint16_t ownerZone, const std::span<const HuntNmView> nms) -> HuntNmMatch
{
    if (line.empty() || nms.empty())
    {
        return {};
    }
    const auto words = huntFixWords(line);
    if (words.empty())
    {
        return {};
    }
    const auto& folded = huntFoldedRows(nms);
    if (ownerZone != 0)
    {
        const auto exactHere = huntNmByName(words, nms, folded, ownerZone, true, HuntNamePass::Exact);
        if (exactHere.kind != HuntNmKind::None)
        {
            return exactHere;
        }
    }
    const auto exactAny = huntNmByName(words, nms, folded, 0, false, HuntNamePass::Exact);
    if (exactAny.kind != HuntNmKind::None)
    {
        return exactAny;
    }
    if (ownerZone != 0)
    {
        const auto fuzzyHere = huntNmByName(words, nms, folded, ownerZone, true, HuntNamePass::Fuzzy);
        if (fuzzyHere.kind != HuntNmKind::None)
        {
            return fuzzyHere;
        }
        const auto letters = huntNmByInitials(words, nms, folded, ownerZone);
        if (letters.kind != HuntNmKind::None)
        {
            return letters;
        }
    }
    return huntNmByName(words, nms, folded, 0, false, HuntNamePass::FuzzyFar);
}

} // namespace bots
