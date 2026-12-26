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

// Short names players actually type. The target is the exact kNms name. A test checks each one is in the table.
struct HuntAlias
{
    std::string_view alias;
    std::string_view name;
};

inline constexpr std::array<HuntAlias, 10> kHuntAliases{ {
    { "jej", "Jaggedy-Eared Jack" },
    { "lizzy", "Leaping Lizzy" },
    { "kb", "King Behemoth" },
    { "ve", "Valkurm Emperor" },
    { "aspi", "Aspidochelone" },
    { "adam", "Adamantoise" },
    { "vorax", "Bloodpool Vorax" },
    { "ropipi", "Sharp-Eared Ropipi" },
    { "colin", "Cargo Crab Colin" },
    { "deggi", "Mee Deggi the Punisher" },
} };

inline auto huntAliasTarget(const std::string_view word) -> std::string_view
{
    for (const auto& row : kHuntAliases)
    {
        if (word == row.alias)
        {
            return row.name;
        }
    }
    return {};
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
        // An apostrophe is not a break: "I've" / "we've" / "you've" must not become the token "ve".
        if (c == '\'')
        {
            continue;
        }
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

// camp / nm, plus hunt, hunting, pop, kill, slay, farm, farming, defeat, beat, help.
// "camps" and "nms" stay from the earlier cue list. "take down" is two words; huntLineCue checks it.
inline auto huntCueWord(const std::string_view word) -> bool
{
    return word == "camp" || word == "camping" || word == "camps" || word == "nm" || word == "nms" || word == "notorious" || word == "hunt" ||
           word == "hunting" || word == "pop" || word == "kill" || word == "slay" || word == "farm" || word == "farming" || word == "defeat" ||
           word == "beat" || word == "help";
}

// A cue that is the player's own hunt word. "help" is not one of these.
inline auto huntRealCue(const std::string_view word) -> bool
{
    return word == "camp" || word == "camping" || word == "camps" || word == "nm" || word == "nms" || word == "notorious" || word == "hunt" ||
           word == "hunting" || word == "pop" || word == "kill" || word == "slay" || word == "farm" || word == "farming" || word == "defeat" ||
           word == "beat";
}

// Two- and three-letter aliases, and the name-like ones, are ordinary words. They need more than "help".
inline auto huntStrictAlias(const std::string_view word) -> bool
{
    if (huntAliasTarget(word).empty())
    {
        return false;
    }
    if (word.size() <= 3)
    {
        return true;
    }
    return word == "adam" || word == "colin" || word == "lizzy" || word == "deggi";
}

// The only words that may stand beside a bare name. "can", "anyone", "help", "need" make it a sentence.
inline auto huntBareTail(const std::string_view word) -> bool
{
    return word == "the" || word == "a" || word == "an" || word == "please" || word == "pls";
}

// True when this strict alias is named on purpose.
// A leading "help with" is the synthetic prefix and is not a cue: the "help" scan starts at cueFrom.
// "help <alias>" counts, unless a later "with" points at something else ("help adam with his ah stuff").
// "help with <alias>" and "help me with <alias>" count when that "help" is the player's.
// The prefix still names an alias that is the whole remainder ("help with jej", "help with adam please"),
// not a sentence that merely starts with one ("help with colin needs help with his ah stuff",
// "help with colin can anyone help me with that", "help with adam need help please").
inline auto huntStrictAliasOk(const std::vector<std::string>& words, const std::size_t at) -> bool
{
    std::size_t cueFrom = 0;
    if (words.size() >= 2 && words[0] == "help" && words[1] == "with")
    {
        cueFrom = 2;
    }
    for (std::size_t i = cueFrom; i < words.size(); ++i)
    {
        if (huntRealCue(words[i]))
        {
            return true;
        }
        if (words[i] == "take" && i + 1 < words.size() && words[i + 1] == "down")
        {
            return true;
        }
    }
    if (at > 0 && words[at - 1] == "with")
    {
        const bool helpWith   = at >= 2 && words[at - 2] == "help";
        const bool helpMeWith = at >= 3 && words[at - 2] == "me" && words[at - 3] == "help";
        if (helpWith || helpMeWith)
        {
            const auto helpAt = helpMeWith ? at - 3 : at - 2;
            if (helpAt >= cueFrom)
            {
                return true;
            }
            // The leading "help with" is the prefix. It counts only when the alias is the whole line.
            // Request words after it ("can anyone help me with that") are a sentence to somebody of that name.
            if (at == cueFrom)
            {
                bool onlyAlias = true;
                for (std::size_t j = at + 1; j < words.size(); ++j)
                {
                    if (!huntBareTail(words[j]))
                    {
                        onlyAlias = false;
                        break;
                    }
                }
                if (onlyAlias)
                {
                    return true;
                }
            }
        }
    }
    if (at > 0 && words[at - 1] == "help")
    {
        for (std::size_t j = at + 1; j < words.size(); ++j)
        {
            if (words[j] == "with")
            {
                return false;
            }
        }
        return true;
    }
    return false;
}

inline auto huntLineCue(const std::vector<std::string>& words) -> bool
{
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (huntCueWord(words[i]))
        {
            return true;
        }
        if (words[i] == "take" && i + 1 < words.size() && words[i + 1] == "down")
        {
            return true;
        }
    }
    return false;
}

// An alias needs a hunt cue. Short and name-like aliases need one in the player's own words.
inline auto huntNmByAlias(const std::vector<std::string>& words, const std::span<const HuntNmView> nms) -> HuntNmMatch
{
    const bool anyCue = huntLineCue(words);
    std::vector<int> hits;
    for (std::size_t w = 0; w < words.size(); ++w)
    {
        const auto& word = words[w];
        const auto name = huntAliasTarget(word);
        if (name.empty())
        {
            continue;
        }
        if (huntStrictAlias(word))
        {
            if (!huntStrictAliasOk(words, w))
            {
                continue;
            }
        }
        else if (!anyCue)
        {
            continue;
        }
        for (std::size_t i = 0; i < nms.size(); ++i)
        {
            if (nms[i].name != name)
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

// "help" alone does not unlock a 3-letter initial. camp / hunt / kill / slay / nm do.
inline auto huntWordsRealCue(const std::vector<std::string>& words) -> bool
{
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (huntRealCue(words[i]))
        {
            return true;
        }
        if (words[i] == "take" && i + 1 < words.size() && words[i + 1] == "down")
        {
            return true;
        }
    }
    return false;
}

// anyZone: no owner-zone hit yet. Take it only when exactly one row in the table has those initials.
inline auto huntNmByInitials(const std::vector<std::string>& words, const std::span<const HuntNmView> nms, const std::vector<HuntFolded>& folded, const std::uint16_t zone,
                             const bool anyZone) -> HuntNmMatch
{
    if (!anyZone && zone == 0)
    {
        return {};
    }
    const auto least = huntWordsRealCue(words) ? std::size_t{ 3 } : std::size_t{ 4 };
    std::vector<int> hits;
    for (const auto& word : words)
    {
        if (word.size() < least || huntFixFiller(word))
        {
            continue;
        }
        for (std::size_t i = 0; i < nms.size(); ++i)
        {
            if (!anyZone && nms[i].zone != zone)
            {
                continue;
            }
            if (folded[i].initials.size() < least || folded[i].initials != word)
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
    if (anyZone && hits.size() != 1)
    {
        return {};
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
    const auto alias = huntNmByAlias(words, nms);
    if (alias.kind != HuntNmKind::None)
    {
        return alias;
    }
    if (ownerZone != 0)
    {
        const auto fuzzyHere = huntNmByName(words, nms, folded, ownerZone, true, HuntNamePass::Fuzzy);
        if (fuzzyHere.kind != HuntNmKind::None)
        {
            return fuzzyHere;
        }
        const auto letters = huntNmByInitials(words, nms, folded, ownerZone, false);
        if (letters.kind != HuntNmKind::None)
        {
            return letters;
        }
    }
    const auto lettersAny = huntNmByInitials(words, nms, folded, 0, true);
    if (lettersAny.kind != HuntNmKind::None)
    {
        return lettersAny;
    }
    return huntNmByName(words, nms, folded, 0, false, HuntNamePass::FuzzyFar);
}

// A second ask that is only the alias: "JEJ? ??". Not a hunt line by itself, so huntNmMatch leaves it alone.
// "wts jej" has a word that is not the alias, so it stays empty.
inline auto huntBareAlias(const std::string_view line) -> std::string_view
{
    const auto words = huntFixWords(line);
    if (words.empty())
    {
        return {};
    }
    std::string_view target;
    for (const auto& word : words)
    {
        if (word.size() < 2)
        {
            return {};
        }
        const auto name = huntAliasTarget(word);
        if (name.empty() || (!target.empty() && target != name))
        {
            return {};
        }
        target = name;
    }
    return target;
}

// The token the player typed, uppercased, when it is an alias. Empty when they used the full name.
inline auto huntAskedWord(const std::string_view line) -> std::string
{
    const auto words = huntFixWords(line);
    for (const auto& word : words)
    {
        if (huntAliasTarget(word).empty())
        {
            continue;
        }
        std::string up = word;
        for (auto& c : up)
        {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        return up;
    }
    return {};
}

enum class HuntRetargetKind : std::uint8_t
{
    Silence,
    Switch,
    Status,
};

enum class HuntTravel : std::uint8_t
{
    OnMyWay,
    InviteSent,
    WaitingZone,
};

struct HuntRetargetAnswer
{
    HuntRetargetKind kind{ HuntRetargetKind::Silence };
    std::string      line;
};

// followThat: the open row is a follow named "that". sameNm: the new name is the row's name.
// No match stays quiet. A different NM, or a follow "that", switches. The same NM reports the state.
inline auto huntRetargetAnswer(const bool followThat, const bool sameNm, const bool matched, const std::string_view nm, const HuntTravel travel) -> HuntRetargetAnswer
{
    if (!matched || nm.empty())
    {
        return {};
    }
    if (followThat || !sameNm)
    {
        HuntRetargetAnswer out;
        out.kind = HuntRetargetKind::Switch;
        out.line = "ok, ";
        out.line.append(nm);
        out.line += " then";
        return out;
    }
    HuntRetargetAnswer out;
    out.kind = HuntRetargetKind::Status;
    if (travel == HuntTravel::InviteSent)
    {
        out.line = "invite sent";
    }
    else if (travel == HuntTravel::WaitingZone)
    {
        out.line = "waiting for you to zone in";
    }
    else
    {
        out.line = "on my way to you";
    }
    return out;
}

// "inviting you" only when an invite will actually go.
// withHelper: this bot is already in the player's party. inParty: some other party.
// A solo player who refused invites hears that, not "invite coming in a moment".
inline auto huntOfferLine(const std::string_view nm, const bool willInvite, const bool inParty, const bool refused, const bool withHelper) -> std::string
{
    std::string line = "I can help with ";
    line.append(nm);
    if (withHelper)
    {
        line += ". you're with me";
        return line;
    }
    if (willInvite)
    {
        line += ", inviting you";
        return line;
    }
    if (inParty)
    {
        line += ". you're in a party: invite me, or leave it and I'll invite you";
        return line;
    }
    if (refused)
    {
        line += ". you refused invites";
        return line;
    }
    line += ", invite coming in a moment";
    return line;
}

// The offer's inParty flag. A sage already in this party is not "some other party".
inline auto huntAskerInOtherParty(const bool playerInParty, const bool withThisHelper) -> bool
{
    return playerInParty && !withThisHelper;
}

inline auto huntTooLowLine(const int level) -> std::string
{
    std::string line = "I'm only level ";
    line += std::to_string(level);
    line += ", too low to help with that yet. ask me anything though";
    return line;
}

// sageFree refuses a bot the steer gate already skips.
inline auto huntSteerFree(const bool filler, const bool subhelp, const bool taken, const bool windowOpen) -> bool
{
    return !filler && !subhelp && !taken && !windowOpen;
}

enum class HuntInviteHold : std::uint8_t
{
    None,
    ZoneLine,
    FullParty,
    Refused,
    InParty,
};

inline auto huntInviteHold(const bool held, const bool playerFull, const bool refused, const bool inParty) -> HuntInviteHold
{
    if (held)
    {
        return HuntInviteHold::ZoneLine;
    }
    if (playerFull)
    {
        return HuntInviteHold::FullParty;
    }
    if (refused)
    {
        return HuntInviteHold::Refused;
    }
    if (inParty)
    {
        return HuntInviteHold::InParty;
    }
    return HuntInviteHold::None;
}

inline auto huntInviteWhy(const HuntInviteHold hold) -> std::string_view
{
    if (hold == HuntInviteHold::ZoneLine)
    {
        return "on a zone line";
    }
    if (hold == HuntInviteHold::FullParty)
    {
        return "you are in a full party";
    }
    if (hold == HuntInviteHold::Refused)
    {
        return "you refused invites";
    }
    if (hold == HuntInviteHold::InParty)
    {
        return "you're in a party: invite me, or leave it and I'll invite you";
    }
    return {};
}

// A bot's invite is declined. The helped player, and a co-helper (the lead's brought invites), still land.
// Another real player is not "a bot's invite".
inline auto helperTakesInvite(const bool fromHelpedPlayer, const bool fromCoHelper, const bool fromOtherBot) -> bool
{
    if (fromHelpedPlayer || fromCoHelper)
    {
        return true;
    }
    return !fromOtherBot;
}

enum class HuntGrace : std::uint8_t
{
    Keep,
    PlayerGone,
    Logout,
    LeftParty,
};

// goneSec is how long GetChar has been null. graceSec is HUNT_ZONE_GRACE_MIN in seconds.
// A visible player is not "gone". Logout wins over the clock. Leaving the party counts only once they are back.
inline auto huntGraceStep(const int goneSec, const int graceSec, const bool sessionGone, const bool present, const bool inParty, const bool joined) -> HuntGrace
{
    if (present)
    {
        if (joined && !inParty)
        {
            return HuntGrace::LeftParty;
        }
        return HuntGrace::Keep;
    }
    if (sessionGone)
    {
        return HuntGrace::Logout;
    }
    if (goneSec > graceSec)
    {
        return HuntGrace::PlayerGone;
    }
    return HuntGrace::Keep;
}

enum class HuntPartyKind : std::uint8_t
{
    Pass,   // the party brain still sees the line
    Nm,     // taken: switch or start a row
    Status, // taken: answer from the row
    Ask,    // "which NM?": said, and left in heard
};

struct HuntPartyLine
{
    HuntPartyKind kind{ HuntPartyKind::Pass };
    int           index{ -1 };
    std::string   name;
    std::string   ask;
};

inline auto huntStatusAsk(const std::string_view line) -> bool
{
    const auto words = huntFixWords(line);
    bool       what  = false;
    bool       plan  = false;
    bool       are   = false;
    bool       you   = false;
    bool       coming = false;
    for (const auto& word : words)
    {
        if (word == "what" || word == "whats")
        {
            what = true;
        }
        if (word == "plan")
        {
            plan = true;
        }
        if (word == "are")
        {
            are = true;
        }
        if (word == "you")
        {
            you = true;
        }
        if (word == "coming")
        {
            coming = true;
        }
    }
    if (what && plan)
    {
        return true;
    }
    return are && you && coming;
}

inline auto huntWhyAsk(const std::string_view line) -> bool
{
    const auto words = huntFixWords(line);
    bool       why   = false;
    bool       invite = false;
    for (const auto& word : words)
    {
        if (word == "why")
        {
            why = true;
        }
        if (word == "invite" || word == "invited")
        {
            invite = true;
        }
    }
    return why && invite;
}

// Hunt words, including slay / kill / defeat / beat / take down, and an lfm / lfg / looking-for ask.
// "help" counts here so "help me camp X" is a request. A name with none of these is left for the party brain.
inline auto huntLineIntent(const std::string_view line) -> bool
{
    const auto words = huntFixWords(line);
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        const auto& word = words[i];
        if (word == "hunt" || word == "hunting" || word == "camp" || word == "camping" || word == "camps" || word == "nm" || word == "nms" ||
            word == "notorious" || word == "pop" || word == "kill" || word == "slay" || word == "farm" || word == "farming" || word == "defeat" ||
            word == "beat" || word == "help" || word == "lfm" || word == "lfg")
        {
            return true;
        }
        if (word == "take" && i + 1 < words.size() && words[i + 1] == "down")
        {
            return true;
        }
        if (word == "looking" && i + 1 < words.size() && words[i + 1] == "for")
        {
            return true;
        }
        if (word == "need" && i + 1 < words.size() && words[i + 1] == "help")
        {
            return true;
        }
    }
    return false;
}

// "are you coming here?" is a status answer and still a follow order. "what's the plan?" is not.
inline auto huntComingFollow(const std::string_view line) -> bool
{
    const auto words = huntFixWords(line);
    bool       coming = false;
    bool       here   = false;
    for (const auto& word : words)
    {
        if (word == "coming" || word == "come")
        {
            coming = true;
        }
        if (word == "here")
        {
            here = true;
        }
    }
    return coming && here;
}

// "invite me if you're going to help". "why did you invite me" is the other ask.
inline auto huntInviteAsk(const std::string_view line) -> bool
{
    const auto words  = huntFixWords(line);
    bool       invite = false;
    bool       help   = false;
    bool       why    = false;
    for (const auto& word : words)
    {
        if (word == "invite")
        {
            invite = true;
        }
        if (word == "help")
        {
            help = true;
        }
        if (word == "why")
        {
            why = true;
        }
    }
    if (why && invite)
    {
        return false;
    }
    return invite && help;
}

// A party line from the helped player. An NM match is taken only when the line has hunt intent.
// "what's the plan?" / "are you coming?" is a status only while the row is live. "pull" stays for planOrder.
inline auto huntPartyLine(const std::string_view line, const std::uint16_t zone, const std::span<const HuntNmView> nms, const bool rowLive) -> HuntPartyLine
{
    const auto hit = huntNmMatch(line, zone, nms);
    if ((hit.kind == HuntNmKind::Ask || hit.kind == HuntNmKind::One) && !huntLineIntent(line))
    {
        return {};
    }
    if (hit.kind == HuntNmKind::Ask && !hit.ask.empty())
    {
        HuntPartyLine out;
        out.kind = HuntPartyKind::Ask;
        out.ask  = hit.ask;
        return out;
    }
    if (hit.kind == HuntNmKind::One && hit.index >= 0 && static_cast<std::size_t>(hit.index) < nms.size())
    {
        HuntPartyLine out;
        out.kind  = HuntPartyKind::Nm;
        out.index = hit.index;
        out.name  = std::string(nms[static_cast<std::size_t>(hit.index)].name);
        return out;
    }
    if (rowLive && huntStatusAsk(line))
    {
        HuntPartyLine out;
        out.kind = HuntPartyKind::Status;
        return out;
    }
    return {};
}

inline auto huntPlanLine(const std::string_view here, const std::string_view nm, const std::string_view nmZone, const bool follow, const bool beside) -> std::string
{
    if (beside)
    {
        if (follow || nm.empty())
        {
            return "with you";
        }
        std::string line = "with you, then ";
        line.append(nm);
        line += " in ";
        line.append(nmZone.empty() ? "somewhere" : nmZone);
        return line;
    }
    std::string line = "heading to you in ";
    line.append(here.empty() ? "somewhere" : here);
    if (follow || nm.empty())
    {
        return line;
    }
    line += ", then ";
    line.append(nm);
    line += " in ";
    line.append(nmZone.empty() ? "somewhere" : nmZone);
    return line;
}

inline auto huntWhyInvite(const std::string_view asked, const std::string_view where) -> std::string
{
    std::string line = "you asked for help with ";
    line.append(asked.empty() ? "the hunt" : asked);
    line += " in ";
    line.append(where.empty() ? "the linkshell" : where);
    return line;
}

enum class HuntSayState : std::uint8_t
{
    Follow,
    Heading,
    Waiting,
    Camping,
    Recent,
};

struct HuntSay
{
    std::string_view player;
    std::string_view nm;
    std::string_view where;
    std::string_view zone;
    std::string_view why;
    HuntSayState     state{ HuntSayState::Follow };
};

// Never " with that". A follow row says to ask them. A closed row keeps one recent line.
inline auto huntHelpingLine(const HuntSay& say) -> std::string
{
    const auto player = say.player.empty() ? std::string_view("a player") : say.player;
    const auto where  = say.where.empty() ? std::string_view("the linkshell") : say.where;
    if (say.state == HuntSayState::Recent)
    {
        std::string line = "You helped ";
        line.append(player);
        line += " with ";
        line.append(say.nm.empty() ? std::string_view("whatever they were doing") : say.nm);
        line += "; it ended: ";
        line.append(say.why);
        return line;
    }
    if (say.state == HuntSayState::Follow)
    {
        std::string line;
        line.append(player);
        line += " asked in ";
        line.append(where);
        line += " for help with whatever they are doing; ask them what";
        return line;
    }
    std::string state;
    if (say.state == HuntSayState::Heading)
    {
        state = "heading to ";
        state.append(say.zone.empty() ? std::string_view("somewhere") : say.zone);
    }
    else if (say.state == HuntSayState::Waiting)
    {
        state = "waiting for ";
        state.append(player);
        state += " to zone in";
    }
    else
    {
        state = "camping ";
        state.append(say.nm);
    }
    std::string line;
    line.append(player);
    line += " asked in ";
    line.append(where);
    line += " for help with ";
    line.append(say.nm);
    line += "; you invited them for that; ";
    line += state;
    return line;
}

// The keyword fallback made no orders. Say the reason. A real job keeps the usual confirm, including "on it".
inline auto huntZeroJobSay(const int jobs, const std::string_view couldNot) -> std::string
{
    if (jobs > 0)
    {
        return {};
    }
    const auto at = couldNot.find("but ");
    if (at == std::string_view::npos)
    {
        return "can't do that";
    }
    auto rest = std::string(couldNot.substr(at + 4));
    const auto stop = rest.find(". Don't");
    if (stop != std::string::npos)
    {
        rest.resize(stop);
    }
    if (!rest.empty() && rest.back() == '.')
    {
        rest.pop_back();
    }
    if (rest.empty())
    {
        return "can't do that";
    }
    return rest;
}

// joined and not in the party ends the help, except while they are zoning, while the helper's party
// list is reloading (partyGap), or for 10s after they are seen again.
// sinceSeenSec < 0 means this is not a fresh reappear, so a real leave ends at once.
inline auto huntLeftParty(const bool joined, const bool inParty, const bool zoning, const int sinceSeenSec, const bool partyGap) -> bool
{
    if (!joined || inParty || zoning || partyGap)
    {
        return false;
    }
    if (sinceSeenSec >= 0 && sinceSeenSec < 10)
    {
        return false;
    }
    return true;
}

// Stamp backAt when the player is seen zoning, or when they reappear after GetChar was null.
inline auto huntMarkBackAt(const bool playerZoning, const bool reappeared) -> bool
{
    return playerZoning || reappeared;
}

// joined, out of the party list, and huntLeftParty said "not yet": the list is reloading after a zone change.
// The helper waits. It does not leave its own party, invite again, or end for "another player".
// Switch off: never, because that path ends the help the moment the player is out of the list.
inline auto huntRegroupWait(const bool fixOn, const bool joined, const bool together, const bool left) -> bool
{
    return fixOn && joined && !together && !left;
}

// HUNT_ZONE_GRACE_MIN. 0 ends on the next look. A huge value waits an hour at most.
inline auto huntGraceMinutes(const std::uint32_t raw) -> std::uint32_t
{
    if (raw > 60)
    {
        return 60;
    }
    return raw;
}

// A retarget above the best level in the helper party does not switch.
inline auto huntRetargetFits(const int bestLevel, const int minLevel) -> bool
{
    if (minLevel <= 0)
    {
        return true;
    }
    return bestLevel >= minLevel;
}

inline auto huntTooStrongLine() -> std::string_view
{
    return "too strong for us";
}

inline auto huntPromiseWords(const std::vector<std::string>& words) -> bool
{
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        const auto& word = words[i];
        if ((word == "ill" || word == "will") && i + 1 < words.size() && words[i + 1] == "help")
        {
            return true;
        }
        if (word == "inviting" && i + 1 < words.size() && words[i + 1] == "you")
        {
            return true;
        }
        if (word == "on" && i + 2 < words.size() && words[i + 1] == "my" && words[i + 2] == "way")
        {
            return true;
        }
        if (word == "see" && i + 2 < words.size() && words[i + 1] == "you" && words[i + 2] == "there")
        {
            return true;
        }
    }
    return false;
}

// A free-chat line that promises help is dropped unless this bot already has a live row for that player.
// A sentence that does not promise is kept ("jej camps are tough. i'll help you" keeps the first sentence).
inline auto huntSafeChat(const std::string_view line, const bool helping) -> std::string
{
    if (helping)
    {
        return std::string(line);
    }
    std::string kept;
    std::string sentence;
    const auto  flush = [&]()
    {
        if (sentence.empty())
        {
            return;
        }
        if (!huntPromiseWords(huntFixWords(sentence)))
        {
            if (!kept.empty())
            {
                kept.push_back(' ');
            }
            kept += sentence;
        }
        sentence.clear();
    };
    for (const char c : line)
    {
        if (c == '.' || c == '!' || c == '?')
        {
            sentence.push_back(c);
            flush();
            continue;
        }
        sentence.push_back(c);
    }
    flush();
    while (!kept.empty() && kept.front() == ' ')
    {
        kept.erase(kept.begin());
    }
    while (!kept.empty() && kept.back() == ' ')
    {
        kept.pop_back();
    }
    return kept;
}

// huntSafeChat filters model chat. A canned tell or callout is a fixed line and is left as written.
inline auto huntModelChat(const bool canned, const std::string_view line, const bool helping) -> std::string
{
    if (canned)
    {
        return std::string(line);
    }
    return huntSafeChat(line, helping);
}

// lfm / lfg / looking for / kill / beat / slay / defeat / take down start a row only when an NM matches.
// No follow from a generic line: "we need to defeat the timer" is not a help ask.
inline auto huntNeedsNm(const std::string_view line) -> bool
{
    const auto words = huntFixWords(line);
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        const auto& word = words[i];
        if (word == "lfm" || word == "lfg" || word == "kill" || word == "beat" || word == "slay" || word == "defeat")
        {
            return true;
        }
        if (word == "looking" && i + 1 < words.size() && words[i + 1] == "for")
        {
            return true;
        }
        if (word == "take" && i + 1 < words.size() && words[i + 1] == "down")
        {
            return true;
        }
    }
    return false;
}

// False when a loose line has no NM: do not open a follow row.
inline auto huntLooseFollow(const bool needsNm, const bool matched) -> bool
{
    if (needsNm && !matched)
    {
        return false;
    }
    return true;
}

// "this nm" / "this one" / "kill this" / "farm this" / "notorious". The same cues wantsHere
// uses, so parseTarget can take the player's target or the zone's NM. "this quest" is not one.
inline auto huntWantsHere(const std::string_view line) -> bool
{
    const auto words = huntFixWords(line);
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        const auto& word = words[i];
        if (word == "nm" || word == "nms" || word == "notorious")
        {
            return true;
        }
        if (i + 1 >= words.size())
        {
            continue;
        }
        const auto& next = words[i + 1];
        if ((word == "this" && next == "one") || (word == "kill" && next == "this") || (word == "farm" && next == "this"))
        {
            return true;
        }
    }
    return false;
}

// A zone-name word of 7 letters or more ("ronfaure"). Shorter ones are ordinary words
// (tower, forest, castle, dunes) and must not open the model on their own.
inline constexpr std::size_t kHuntPlaceWord = 7;

inline auto huntNamesPlace(const std::string_view line, const std::span<const std::string_view> zoneNames) -> bool
{
    const auto said = huntFixWords(line);
    for (const auto zone : zoneNames)
    {
        const auto parts = huntFixWords(zone);
        for (const auto& part : parts)
        {
            if (part.size() < kHuntPlaceWord)
            {
                continue;
            }
            for (const auto& word : said)
            {
                if (word == part)
                {
                    return true;
                }
            }
        }
    }
    return false;
}

// A loose line that still names something: "this nm here", or a place. A mob kind we have
// no list for ("rabbit" with no nm word and no place) does not count.
inline auto huntDescribedAsk(const std::string_view line, const std::span<const std::string_view> zoneNames) -> bool
{
    if (huntWantsHere(line))
    {
        return true;
    }
    return huntNamesPlace(line, zoneNames);
}

// The 20s party break-up waits while a hunt row is live. huntHelpSteer owns that party
// until its own zone grace ends. No row, or the switch off: the break-up runs as before.
inline auto huntHoldPlayerGone(const bool fixOn, const bool huntActive) -> bool
{
    return fixOn && huntActive;
}

// A co-helper already in its lead's party counts as joined, so a player zone does not
// make it leaveParty before its own steer has seen the player in the list.
inline auto huntCohelperJoined(const bool fixOn, const bool isLead, const bool togetherWithPlayer, const bool inLeadParty) -> bool
{
    return fixOn && !isLead && !togetherWithPlayer && inLeadParty;
}

// A brought helper who is out of the lead's party, with no invite still pending, can be
// invited again. sinceFillSec is how long this slot has been filled; under 30s stays, so
// a fresh invite is not cleared before the client answers, and a re-invite is one per 30s.
inline auto huntBroughtRelease(const bool inParty, const bool pending, const int sinceFillSec) -> bool
{
    if (inParty || pending || sinceFillSec < 30)
    {
        return false;
    }
    return true;
}

// A say, shout, or tell that names an NM while a row is already live is a retarget (level check), not startHelp.
inline auto huntChatRetargets(const bool rowLive, const bool namedNm) -> bool
{
    return rowLive && namedNm;
}

// How long a "which NM?" question stays open for a bare name.
inline constexpr int kHuntWhichSec = 120;

inline auto huntWhichOpen(const int sinceAskSec) -> bool
{
    return sinceAskSec >= 0 && sinceAskSec < kHuntWhichSec;
}

// noteHuntChat's party gate. A party line is hunt help's when it is a help request ("help me camp X"),
// or a bare NM name that answers an open "which NM?". Anything else in party chat stays with planOrder.
// Say, shout and tell lines are not gated here.
inline auto huntPartyGate(const bool party, const bool helpRequest, const bool whichOpen, const bool bareName) -> bool
{
    if (!party)
    {
        return true;
    }
    return helpRequest || (whichOpen && bareName);
}

// A bare name in party chat, with no hunt word. An open "which NM?" takes an alias or a full name.
// With no question open, an alias still switches a live row (the "JEJ?" follow-up). A full name does not:
// "Serket" typed on a quest follow row is left for the party brain.
inline auto huntBareTakes(const bool rowLive, const bool whichOpen, const bool alias) -> bool
{
    if (whichOpen)
    {
        return true;
    }
    return rowLive && alias;
}

// A reply that is only an alias, or only one NM's full name. A hunt sentence is not one.
inline auto huntBareFollowName(const std::string_view line, const std::uint16_t zone, const std::span<const HuntNmView> nms) -> std::string
{
    const auto alias = huntBareAlias(line);
    if (!alias.empty())
    {
        return std::string(alias);
    }
    if (huntLineIntent(line) || nms.empty())
    {
        return {};
    }
    const auto hit = huntNmMatch(line, zone, nms);
    if (hit.kind != HuntNmKind::One || hit.index < 0 || static_cast<std::size_t>(hit.index) >= nms.size())
    {
        return {};
    }
    const auto name      = nms[static_cast<std::size_t>(hit.index)].name;
    const auto nameWords = huntFixWords(name);
    const auto said      = huntFixWords(line);
    for (const auto& word : said)
    {
        bool inName = false;
        for (const auto& part : nameWords)
        {
            if (part == word)
            {
                inName = true;
                break;
            }
        }
        if (inName)
        {
            continue;
        }
        if (huntBareTail(word))
        {
            continue;
        }
        return {};
    }
    for (const auto& part : nameWords)
    {
        bool saidIt = false;
        for (const auto& word : said)
        {
            if (word == part)
            {
                saidIt = true;
                break;
            }
        }
        if (!saidIt)
        {
            return {};
        }
    }
    return std::string(name);
}

// No lead: empty, so the ask falls through to a first offer. Already with the lead: not "you're in a party".
inline auto huntInviteReply(const bool hasLead, const bool inOtherParty, const bool withLead, const bool refused, const bool held) -> std::string_view
{
    if (!hasLead)
    {
        return {};
    }
    if (withLead)
    {
        return "you're with me";
    }
    if (inOtherParty)
    {
        return "you're in a party: invite me, or leave it and I'll invite you";
    }
    if (refused)
    {
        return "you refused invites";
    }
    if (held)
    {
        return "on a zone line";
    }
    return "inviting you";
}

// Handled shout key. noteSageChat erases this from every bot's heard.
inline auto huntShoutKey(const std::string_view from, const std::string_view text) -> std::string
{
    std::string key = "h|";
    key.append(from);
    key.push_back('|');
    key.append(text);
    return key;
}

// helpIntent's list from before HUNTHELP_FIX. "helping me with" is not one of these.
inline auto huntClassicAsk(const std::string_view line) -> bool
{
    static constexpr std::string_view keys[] = {
        "help farm",      "help me farm", "help with",        "help me with",
        "help killing",   "help kill",    "help me kill",     "need help",
        "lf help",        "lfh",          "looking for help", "anyone help",
        "somebody help",  "someone help", "anybody help",     "help on",
    };
    for (const auto key : keys)
    {
        if (line.find(key) != std::string_view::npos)
        {
            return true;
        }
    }
    return false;
}

inline auto huntNegationWord(const std::string_view word) -> bool
{
    static constexpr std::string_view words[] = {
        "not", "never", "no", "nobody", "noone", "wasnt", "cant", "couldnt", "cannot",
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

inline auto huntThanksWord(const std::string_view word) -> bool
{
    static constexpr std::string_view words[] = {
        "thanks", "thank", "thx", "ty", "tyvm", "thanx",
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

inline auto huntNegatedBefore(const std::vector<std::string>& words, const std::size_t at) -> bool
{
    for (std::size_t i = 0; i < words.size() && i < at; ++i)
    {
        if (huntNegationWord(words[i]))
        {
            return true;
        }
    }
    return false;
}

inline auto huntThanksAnywhere(const std::vector<std::string>& words) -> bool
{
    for (const auto& word : words)
    {
        if (huntThanksWord(word))
        {
            return true;
        }
    }
    return false;
}

inline auto huntAskerWord(const std::string_view word) -> bool
{
    return word == "anyone" || word == "someone" || word == "somebody" || word == "anybody";
}

// Thanks, or a refusal of the ask. "wasn't able to help me kill" and "no one is able" are refusals.
// "can't someone help" is still an ask. "no potions" is not a refusal. Switch off does not call this.
inline auto huntLineDeclined(const std::string_view line) -> bool
{
    const auto words = huntFixWords(line);
    if (huntThanksAnywhere(words))
    {
        return true;
    }
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (!huntNegationWord(words[i]))
        {
            continue;
        }
        if (words[i] == "nobody" || words[i] == "noone" || words[i] == "never")
        {
            return true;
        }
        if (words[i] == "no" && i + 1 < words.size() && words[i + 1] == "one")
        {
            return true;
        }
        if ((words[i] == "cant" || words[i] == "cannot") && i + 1 < words.size() && huntAskerWord(words[i + 1]))
        {
            continue;
        }
        if (i + 1 >= words.size())
        {
            continue;
        }
        const auto& next = words[i + 1];
        if (next == "able" || next == "up" || next == "help" || next == "helping")
        {
            return true;
        }
    }
    return false;
}

// A whole word, or a whole phrase. "quest" does not match "request" or "conquest".
inline auto huntBounded(const std::string_view line, const std::string_view key) -> bool
{
    std::size_t at = 0;
    while (at < line.size())
    {
        const auto found = line.find(key, at);
        if (found == std::string_view::npos)
        {
            return false;
        }
        const bool left  = found == 0 || line[found - 1] == ' ';
        const auto end   = found + key.size();
        const bool right = end == line.size() || line[end] == ' ';
        if (left && right)
        {
            return true;
        }
        at = found + 1;
    }
    return false;
}

inline auto huntAskerBefore(const std::vector<std::string>& words, const std::size_t at) -> bool
{
    static constexpr std::string_view askers[] = { "anyone", "someone", "somebody", "anybody" };
    for (std::size_t i = 0; i < words.size() && i < at; ++i)
    {
        for (const auto asker : askers)
        {
            if (words[i] == asker)
            {
                return true;
            }
        }
    }
    return false;
}

// "me", or a hunt word, after "up for helping" / "able to help". "with" alone is not one.
inline auto huntAfterCue(const std::vector<std::string>& words, const std::size_t at) -> bool
{
    static constexpr std::string_view cues[] = {
        "me", "hunt", "hunting", "kill", "killing", "camp", "camping", "nm", "nms", "notorious", "farm", "farming",
    };
    for (std::size_t i = at; i < words.size(); ++i)
    {
        for (const auto cue : cues)
        {
            if (words[i] == cue)
            {
                return true;
            }
        }
    }
    return false;
}

// First hit of seq that a refusal does not sit in front of. words.size() when there is none.
inline auto huntLiveSeq(const std::vector<std::string>& words, const std::span<const std::string_view> seq) -> std::size_t
{
    if (seq.empty() || words.size() < seq.size())
    {
        return words.size();
    }
    const auto last = words.size() - seq.size();
    for (std::size_t i = 0; i <= last; ++i)
    {
        bool same = true;
        for (std::size_t k = 0; k < seq.size(); ++k)
        {
            if (words[i + k] != seq[k])
            {
                same = false;
                break;
            }
        }
        if (same && !huntNegatedBefore(words, i))
        {
            return i;
        }
    }
    return words.size();
}

// HUNTHELP_FIX ask phrases the older list misses. "up for helping" and "able to help" need an
// asker in front (anyone / someone / somebody / anybody) and "me" or a hunt word after.
// A refusal in front (not, never, no, nobody, wasn't, can't, couldn't) is not an ask.
// Thanks, thx, and ty are not asks. "can someone help", "lf help", and "helping me hunt|with|kill|camp"
// stay asks. Opening a row still needs a name: huntExtraRowOk.
inline auto huntExtraAsk(const std::string_view line) -> bool
{
    const auto words = huntFixWords(line);
    if (huntThanksAnywhere(words))
    {
        return false;
    }
    static constexpr std::string_view upHelping[]  = { "up", "for", "helping" };
    static constexpr std::string_view upToHelp[]   = { "up", "for", "to", "help" };
    static constexpr std::string_view ableToHelp[] = { "able", "to", "help" };
    static constexpr std::string_view canSomeone[] = { "can", "someone", "help" };
    static constexpr std::string_view lfHelp[]     = { "lf", "help" };
    const auto up = huntLiveSeq(words, upHelping);
    if (up < words.size() && huntAskerBefore(words, up) && huntAfterCue(words, up + 3))
    {
        return true;
    }
    const auto upTo = huntLiveSeq(words, upToHelp);
    if (upTo < words.size() && huntAskerBefore(words, upTo) && huntAfterCue(words, upTo + 4))
    {
        return true;
    }
    const auto able = huntLiveSeq(words, ableToHelp);
    if (able < words.size() && huntAskerBefore(words, able) && huntAfterCue(words, able + 3))
    {
        return true;
    }
    if (huntLiveSeq(words, canSomeone) < words.size() || huntLiveSeq(words, lfHelp) < words.size())
    {
        return true;
    }
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (words[i] == "lfhelp" && !huntNegatedBefore(words, i))
        {
            return true;
        }
    }
    for (std::size_t i = 0; i + 2 < words.size(); ++i)
    {
        if (huntNegatedBefore(words, i))
        {
            continue;
        }
        if (words[i] == "helping" && words[i + 1] == "me" &&
            (words[i + 2] == "hunt" || words[i + 2] == "with" || words[i + 2] == "kill" || words[i + 2] == "camp"))
        {
            return true;
        }
    }
    return false;
}

// An extra-only ask opens a row when the line names an NM, a place, or a quest cue.
// "helping me with crafting" does not. A classic "someone help" line is not this gate.
// Switch off passes extraAsk false and is left alone.
inline auto huntExtraRowOk(const bool extraAsk, const bool classicAsk, const bool named) -> bool
{
    if (!extraAsk || classicAsk)
    {
        return true;
    }
    return named;
}

// Quest, mission, or escort. Sage's follow cues, so "helping me with the quest" still opens
// a row. "crafting" is not one of these.
inline auto huntFollowCue(const std::string_view line) -> bool
{
    static constexpr std::string_view keys[] = {
        "quest", "mission", "escort", "subjob", "rank",
        "take me to", "walk me to", "get me to", "help me get to",
    };
    for (const auto key : keys)
    {
        if (huntBounded(line, key))
        {
            return true;
        }
    }
    // "bastok 2-3" after the fold drops the dash. The line is already folded.
    for (const std::string_view nation : { "bastok ", "sandoria ", "san doria ", "windurst ", "windy " })
    {
        const auto at = line.find(nation);
        if (at == std::string_view::npos)
        {
            continue;
        }
        const bool left = at == 0 || line[at - 1] == ' ';
        const auto rest = at + nation.size();
        if (left && rest < line.size() && std::isdigit(static_cast<unsigned char>(line[rest])))
        {
            return true;
        }
    }
    return false;
}

// A question while a helper is on a placeholder camp. UpWhere is "is it up" / "where is it"
// (and "is the ph up"). Placeholder is "are you hunting the place holder?" / "PH".
enum class HuntCampQ : std::uint8_t
{
    None,
    Placeholder,
    UpWhere,
};

// A party order in the same line is not a camp question. "stop killing the placeholder" still pulls.
inline auto huntCampOrderWord(const std::string_view word) -> bool
{
    return word == "pull" || word == "stop" || word == "attack" || word == "assist" || word == "camp" || word == "follow" || word == "sleep" ||
           word == "stun" || word == "claim" || word == "hold" || word == "disengage" || word == "back";
}

inline auto huntCampQuestion(const std::string_view line) -> HuntCampQ
{
    const auto words   = huntFixWords(line);
    bool       ph      = false;
    bool       ask     = line.find('?') != std::string_view::npos;
    bool       saidUp  = false;
    bool       upWhere = false;
    bool       order   = false;
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        const auto& word = words[i];
        if (huntCampOrderWord(word))
        {
            order = true;
        }
        if (word == "placeholder" || word == "placeholders" || word == "ph")
        {
            ph = true;
        }
        if (word == "place" && i + 1 < words.size() && (words[i + 1] == "holder" || words[i + 1] == "holders"))
        {
            ph = true;
        }
        // "are" is a question in "are you" / "are they" / "are the". "we are on the ph" is a statement.
        if (word == "where")
        {
            ask = true;
        }
        if (word == "are" && i + 1 < words.size() && (words[i + 1] == "you" || words[i + 1] == "they" || words[i + 1] == "the"))
        {
            ask = true;
        }
        if (word == "up" && (i + 1 >= words.size() || (words[i + 1] != "to" && words[i + 1] != "for")))
        {
            saidUp = true;
        }
        if ((word == "is" || word == "was") && i + 2 < words.size() && (words[i + 1] == "it" || words[i + 1] == "he" || words[i + 1] == "she") &&
            words[i + 2] == "up" && (i + 3 >= words.size() || words[i + 3] != "to"))
        {
            upWhere = true;
        }
        if (word == "where" && i + 2 < words.size() && words[i + 1] == "is" &&
            (words[i + 2] == "it" || words[i + 2] == "he" || words[i + 2] == "she"))
        {
            upWhere = true;
        }
    }
    if (order)
    {
        return HuntCampQ::None;
    }
    if (upWhere || (ph && saidUp))
    {
        return HuntCampQ::UpWhere;
    }
    if (ph && ask)
    {
        return HuntCampQ::Placeholder;
    }
    return HuntCampQ::None;
}

// "Forest Hare" -> "Forest Hares". A comma list uses the first name. Empty when there is no name.
inline auto huntPhPlural(const std::string_view name) -> std::string
{
    auto one = name;
    const auto comma = name.find(',');
    if (comma != std::string_view::npos)
    {
        one = name.substr(0, comma);
    }
    while (!one.empty() && one.back() == ' ')
    {
        one.remove_suffix(1);
    }
    while (!one.empty() && one.front() == ' ')
    {
        one.remove_prefix(1);
    }
    if (one.empty())
    {
        return {};
    }
    std::string out(one);
    const auto  last = static_cast<unsigned char>(out.back());
    if (std::tolower(last) != 's')
    {
        out.push_back('s');
    }
    return out;
}

// Fixed camp answer. The NM's name when it is up. Otherwise the placeholder they are killing,
// or that it is not up yet. Empty when the line is not that question.
inline auto huntCampAnswer(const HuntCampQ kind, const std::string_view placeholder, const std::string_view nm, const bool nmUp) -> std::string
{
    if (kind == HuntCampQ::None)
    {
        return {};
    }
    if (nmUp && !nm.empty())
    {
        std::string line = "Yes, ";
        line.append(nm);
        line += " is up";
        return line;
    }
    if (kind == HuntCampQ::Placeholder)
    {
        const auto plural = huntPhPlural(placeholder);
        if (!plural.empty())
        {
            std::string line = "Yes, killing the ";
            line += plural;
            line += ", it pops from one of them";
            return line;
        }
    }
    return "Not up yet, we're on the placeholders";
}

// A JP bot stays quiet on an English linkshell line. A tell or a say is not this.
inline auto huntJpLinkshellQuiet(const bool linkshell, const bool english) -> bool
{
    return linkshell && english;
}

// The fixed "jp only" line, and nothing longer. "What is jp?" is a different sentence.
inline auto huntJpOnlyLine(const std::string_view text) -> bool
{
    const auto words = huntFixWords(text);
    return words.size() == 2 && words[0] == "jp" && words[1] == "only";
}

// Bots do not answer another bot's "jp only". A real player saying it is left for chat.
inline auto huntIgnoreJpOnly(const bool fromBot, const std::string_view text) -> bool
{
    return fromBot && huntJpOnlyLine(text);
}

// How close to the camp point counts as being there. The same distance as engaging the camp.
inline constexpr float kHuntCampNear = 25.0f;

struct HuntCampAt
{
    bool ph{};
    bool nm{};
};

// ph and nm only once the helper is in the NM zone and at the camp: fighting a placeholder
// that is within kHuntCampNear of the camp point, fighting the NM, or standing that close.
// A placeholder-family mob elsewhere in the zone does not count. Walking in sets neither.
// The NM being up wins, so the answer names it.
inline auto huntCampAt(const bool inZone, const bool nmUp, const bool engagedPh, const bool engagedNm, const bool near) -> HuntCampAt
{
    HuntCampAt at;
    if (!inZone)
    {
        return at;
    }
    if (nmUp && (near || engagedNm || engagedPh))
    {
        at.nm = true;
        return at;
    }
    if (!nmUp && (near || engagedPh))
    {
        at.ph = true;
    }
    return at;
}

// CheckMob / SoloCon::Tough. A helper spends a two-hour when the party would con the mob
// Tough or above, a member is in red HP (under this percent), or several mobs are awake on the party.
inline constexpr std::uint8_t kHuntTwoHourCon = 5;
inline constexpr std::uint8_t kHuntRedHp      = 25;

inline auto huntHelperTwoHour(const std::uint8_t partyCon, const bool redHp, const bool linked = false) -> bool
{
    if (redHp || linked)
    {
        return true;
    }
    return partyCon >= kHuntTwoHourCon;
}

} // namespace bots
