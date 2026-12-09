//
// Pure crafter-request logic. The runtime (bot_crafter.cpp) loads synth_recipes and calls these.
// Tests compile this header alone: no server, no settings.
//

#pragma once

#include <array>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bots::crafter
{

inline constexpr int kCrafts = 8;
inline constexpr int kQueueMax  = 3; // waiting behind the one being served, when materials are granted
inline constexpr int kQueuePaid = 5; // waiting behind the one being served, when the player trades the materials

inline constexpr std::array<const char*, kCrafts> kCraftName = {
    "woodworking", "smithing", "goldsmithing", "clothcraft", "leathercraft", "bonecraft", "alchemy", "cooking",
};

inline auto foldCraft(std::string_view raw) -> std::string
{
    std::string out;
    out.reserve(raw.size());
    bool space = false;
    for (unsigned char c : raw)
    {
        if (c == '\'' || c == '`')
        {
            continue;
        }
        if (c == '_' || std::isspace(c) != 0)
        {
            space = !out.empty();
            continue;
        }
        if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' || c == '+')
        {
            if (space)
            {
                out.push_back(' ');
                space = false;
            }
            out.push_back(static_cast<char>(std::tolower(c)));
            continue;
        }
        // Anything else (punctuation) breaks the word, same as a space.
        space = !out.empty();
    }
    return out;
}

inline auto isWordAt(std::string_view line, std::size_t at, std::string_view word) -> bool
{
    if (at + word.size() > line.size() || line.compare(at, word.size(), word) != 0)
    {
        return false;
    }
    const auto end = at + word.size();
    const bool left  = at == 0 || line[at - 1] == ' ';
    const bool right = end == line.size() || line[end] == ' ';
    return left && right;
}

inline auto hasWord(std::string_view line, std::string_view word) -> bool
{
    std::size_t at = 0;
    while ((at = line.find(word, at)) != std::string_view::npos)
    {
        if (isWordAt(line, at, word))
        {
            return true;
        }
        at += word.size();
    }
    return false;
}

inline auto lastWordAt(std::string_view line, std::string_view word) -> std::size_t
{
    std::size_t found = std::string_view::npos;
    std::size_t at    = 0;
    while ((at = line.find(word, at)) != std::string_view::npos)
    {
        if (isWordAt(line, at, word))
        {
            found = at;
        }
        at += word.size();
    }
    return found;
}

inline auto startsWord(std::string_view line, std::string_view word) -> bool
{
    return isWordAt(line, 0, word);
}

// The craft the shout names, or -1. Goldsmith is checked before smith, and so on.
inline auto namedCraft(std::string_view line) -> int
{
    if (line.find("goldsmith") != std::string_view::npos)
    {
        return 2;
    }
    if (line.find("blacksmith") != std::string_view::npos || line.find("smithing") != std::string_view::npos || hasWord(line, "smith"))
    {
        return 1;
    }
    if (line.find("woodwork") != std::string_view::npos || line.find("carpenter") != std::string_view::npos || hasWord(line, "wood"))
    {
        return 0;
    }
    if (line.find("cloth") != std::string_view::npos || line.find("weaver") != std::string_view::npos || hasWord(line, "weave") || hasWord(line, "sew"))
    {
        return 3;
    }
    if (line.find("leather") != std::string_view::npos || line.find("tanner") != std::string_view::npos)
    {
        return 4;
    }
    if (line.find("bonecraft") != std::string_view::npos || line.find("boneworker") != std::string_view::npos || hasWord(line, "bone"))
    {
        return 5;
    }
    if (line.find("alchemy") != std::string_view::npos || line.find("alchemist") != std::string_view::npos || hasWord(line, "alch"))
    {
        return 6;
    }
    if (line.find("cooking") != std::string_view::npos || line.find("culinarian") != std::string_view::npos || hasWord(line, "cook") || hasWord(line, "chef"))
    {
        return 7;
    }
    return -1;
}

inline auto isCraftWord(std::string_view word) -> bool
{
    return word == "wood" || word == "woodworking" || word == "carpenter" || word == "carpentry" || word == "smith" || word == "smithing" ||
           word == "blacksmith" || word == "gold" || word == "goldsmith" || word == "goldsmithing" || word == "cloth" || word == "clothcraft" ||
           word == "weaver" || word == "weaving" || word == "leather" || word == "leathercraft" || word == "tanner" || word == "tanning" ||
           word == "bone" || word == "bonecraft" || word == "boneworker" || word == "alchemy" || word == "alchemist" || word == "alch" ||
           word == "cook" || word == "cooking" || word == "chef" || word == "culinarian" || word == "synth" || word == "crafter";
}

// Grok merge fix round (Claude #3): a player advertising ("can make bronze swords", "selling ...") is not asking.
inline auto adShout(std::string_view line) -> bool
{
    return line.starts_with("can make ") || line == "can make" || line.starts_with("i can make ") || startsWord(line, "selling");
}

// Grok merge fix round (Claude #3, agy #1): a shout that is about crafting on its own terms. A bare make / making / made
// ("anyone want to make a static?") is not. Only these get the "no recipe" tell when no recipe matches.
inline auto craftIntent(std::string_view line) -> bool
{
    if (namedCraft(line) >= 0)
    {
        return true;
    }
    for (const char* word : { "craft", "crafting", "crafted", "crafter", "synth", "synthd", "synthesize", "cook", "cooked", "cooking", "smith",
                              "weave", "weaving" })
    {
        if (hasWord(line, word))
        {
            return true;
        }
    }
    return false;
}

// Item phrase from a folded shout. Empty when the line is not asking for something to be made.
inline auto craftAskPhrase(std::string_view line) -> std::string
{
    if (line.empty() || adShout(line))
    {
        return {};
    }
    const bool request = hasWord(line, "can") || hasWord(line, "could") || hasWord(line, "anyone") || hasWord(line, "please") ||
                         hasWord(line, "need") || hasWord(line, "want") || hasWord(line, "lf") || hasWord(line, "lfg") ||
                         line.find("looking for") != std::string_view::npos || startsWord(line, "make") || startsWord(line, "craft") ||
                         startsWord(line, "cook") || startsWord(line, "synth") || startsWord(line, "smith") || startsWord(line, "weave") ||
                         line.find("make me") != std::string_view::npos || line.find("craft me") != std::string_view::npos ||
                         line.find("cook me") != std::string_view::npos;
    if (!request)
    {
        return {};
    }

    static constexpr std::array<const char*, 10> kVerbs = {
        "crafting", "cooking", "weaving", "making", "craft", "make", "synth", "cook", "smith", "weave",
    };
    std::size_t bestAt = std::string_view::npos;
    std::size_t bestN  = 0;
    for (const char* verb : kVerbs)
    {
        const auto at = lastWordAt(line, verb);
        if (at == std::string_view::npos)
        {
            continue;
        }
        if (bestAt == std::string_view::npos || at > bestAt)
        {
            bestAt = at;
            bestN  = std::string_view(verb).size();
        }
    }

    std::string phrase;
    if (bestAt != std::string_view::npos)
    {
        auto rest = bestAt + bestN;
        if (rest < line.size() && line[rest] == ' ')
        {
            ++rest;
        }
        phrase.assign(line.substr(rest));
    }
    else
    {
        // "need a bronze sword crafted": the participle is the verb, and the item sits in front of it.
        for (const char* part : { "crafted", "made", "cooked" })
        {
            const auto at = lastWordAt(line, part);
            if (at == std::string_view::npos || at == 0)
            {
                continue;
            }
            std::size_t from = 0;
            for (const char* cue : { "need", "want", "lf", "lfg" })
            {
                const auto cueAt = lastWordAt(line, cue);
                if (cueAt != std::string_view::npos && cueAt < at)
                {
                    from = std::max(from, cueAt + std::string_view(cue).size());
                }
            }
            if (from < line.size() && line[from] == ' ')
            {
                ++from;
            }
            if (from < at)
            {
                phrase.assign(line.substr(from, at - from));
                while (!phrase.empty() && phrase.back() == ' ')
                {
                    phrase.pop_back();
                }
            }
            break;
        }
    }

    auto trimToken = [](std::string& text, const bool front, const std::string_view token) -> bool
    {
        if (front)
        {
            if (text == token)
            {
                text.clear();
                return true;
            }
            if (text.size() > token.size() && text.compare(0, token.size(), token) == 0 && text[token.size()] == ' ')
            {
                text.erase(0, token.size() + 1);
                return true;
            }
            return false;
        }
        if (text == token)
        {
            text.clear();
            return true;
        }
        if (text.size() > token.size() + 1 && text.compare(text.size() - token.size(), token.size(), token) == 0 &&
            text[text.size() - token.size() - 1] == ' ')
        {
            text.erase(text.size() - token.size() - 1);
            return true;
        }
        return false;
    };

    bool moved = true;
    while (moved && !phrase.empty())
    {
        moved = false;
        for (const char* token : { "me", "us", "a", "an", "the", "some", "please" })
        {
            moved = trimToken(phrase, true, token) || moved;
        }
    }
    moved = true;
    while (moved && !phrase.empty())
    {
        moved = false;
        for (const char* token : { "please", "thanks", "thank", "crafted", "made", "cooked", "synthd", "for me", "for us" })
        {
            moved = trimToken(phrase, false, token) || moved;
        }
    }
    if (phrase.empty() || isCraftWord(phrase))
    {
        return {};
    }
    return phrase;
}

// Lookup keys: the phrase, a trailing " +N" removed, then a simple plural stem.
inline auto nameKeys(std::string_view phrase) -> std::vector<std::string>
{
    std::vector<std::string> keys;
    const auto add = [&](std::string_view text)
    {
        if (text.empty())
        {
            return;
        }
        const std::string key(text);
        for (const auto& have : keys)
        {
            if (have == key)
            {
                return;
            }
        }
        keys.push_back(key);
    };
    const auto stem = [&](std::string_view text)
    {
        if (text.size() > 3 && text.ends_with("es") && !text.ends_with("ss"))
        {
            add(text.substr(0, text.size() - 2));
        }
        if (text.size() > 2 && text.ends_with('s') && !text.ends_with("ss"))
        {
            add(text.substr(0, text.size() - 1));
        }
    };
    add(phrase);
    const auto plus = phrase.rfind(" +");
    if (plus != std::string_view::npos && plus + 3 <= phrase.size())
    {
        const auto rank = phrase.substr(plus + 2);
        if (rank == "1" || rank == "2" || rank == "3")
        {
            add(phrase.substr(0, plus));
            stem(phrase.substr(0, plus));
        }
    }
    stem(phrase);
    return keys;
}

// Index into foldedNames, or -1. Exact key first, then the stems from nameKeys.
inline auto matchCraftName(std::string_view phrase, const std::vector<std::string>& foldedNames) -> int
{
    for (const auto& key : nameKeys(phrase))
    {
        for (std::size_t i = 0; i < foldedNames.size(); ++i)
        {
            if (foldedNames[i] == key)
            {
                return static_cast<int>(i);
            }
        }
    }
    return -1;
}

// Highest skill requirement. Ties take the earlier craft. -1 when the recipe uses none.
inline auto craftOwner(const uint8_t need[8]) -> int
{
    int best = -1;
    int cap  = 0;
    for (int i = 0; i < kCrafts; ++i)
    {
        if (need[i] > cap)
        {
            cap  = need[i];
            best = i;
        }
    }
    return best;
}

// Which recipe row answers. Prefer the craft the shout names when one of the rows is that craft.
// Otherwise the row with the lowest main-skill requirement. Ties keep the earlier row.
inline auto pickRecipe(std::string_view shout, const std::vector<std::array<uint8_t, 8>>& needs) -> int
{
    const int named = namedCraft(shout);
    int       best  = -1;
    bool      namedHit = false;
    int       bestNeed = 0;
    for (int i = 0; i < static_cast<int>(needs.size()); ++i)
    {
        const int main = craftOwner(needs[static_cast<std::size_t>(i)].data());
        if (main < 0)
        {
            continue;
        }
        const bool hit  = named >= 0 && main == named;
        const int  need = needs[static_cast<std::size_t>(i)][static_cast<std::size_t>(main)];
        const bool take = best < 0 || (hit && !namedHit) || (hit == namedHit && (need < bestNeed || (need == bestNeed && i < best)));
        // A named-craft row beats an unnamed one. Once any named row exists, unnamed rows stay out.
        if (named >= 0 && namedHit && !hit)
        {
            continue;
        }
        if (!take)
        {
            continue;
        }
        best     = i;
        bestNeed = need;
        namedHit = namedHit || hit;
    }
    return best;
}

// Grok merge fix round (agy #11): rows the online crafter can actually make (every skill column covered) come first.
// With none, every row is in play, so the player still hears "above my skill" for the best one.
inline auto pickRecipe(std::string_view shout, const std::vector<std::array<uint8_t, 8>>& needs, const std::vector<bool>& makeable) -> int
{
    std::vector<std::array<uint8_t, 8>> some;
    std::vector<int>                    at;
    for (std::size_t i = 0; i < needs.size() && i < makeable.size(); ++i)
    {
        if (makeable[i])
        {
            some.push_back(needs[i]);
            at.push_back(static_cast<int>(i));
        }
    }
    if (some.empty())
    {
        return pickRecipe(shout, needs);
    }
    const int picked = pickRecipe(shout, some);
    return picked < 0 ? -1 : at[static_cast<std::size_t>(picked)];
}

// Grok merge fix round (agy #4): how many to put from each bag stack, in slot order, up to the eight trade rows.
// The sum can be under want when the stacks (or eight rows) hold less.
inline auto splitTrade(const uint32_t want, const std::vector<uint32_t>& stacks) -> std::vector<uint32_t>
{
    std::vector<uint32_t> out;
    uint32_t              left = want == 0 ? 1 : want;
    for (const auto have : stacks)
    {
        if (left == 0 || out.size() >= 8)
        {
            break;
        }
        if (have == 0)
        {
            out.push_back(0);
            continue;
        }
        const auto take = have < left ? have : left;
        out.push_back(take);
        left -= take;
    }
    while (!out.empty() && out.back() == 0)
    {
        out.pop_back();
    }
    return out;
}

enum class QueueAct : uint8_t
{
    Take,  // no job in progress
    Queue, // waiting behind the one in progress
    Full,  // cap already waiting
};

struct QueueOffer
{
    QueueAct act{ QueueAct::Full };
    int      place{}; // 1 when taken, 2..cap+1 when queued
};

// cap is how many may wait behind the one being served. The free path uses kQueueMax.
inline auto offerQueue(const bool active, const int queued, const int cap = kQueueMax) -> QueueOffer
{
    if (!active)
    {
        return QueueOffer{ QueueAct::Take, 1 };
    }
    if (cap > 0 && queued < cap)
    {
        return QueueOffer{ QueueAct::Queue, queued + 2 };
    }
    return QueueOffer{ QueueAct::Full, 0 };
}

// True when this player already has the active request or one of the waiting ones.
inline auto playerHasRequest(const uint32_t playerId, const uint32_t activeId, const std::vector<uint32_t>& waiting) -> bool
{
    if (playerId == 0)
    {
        return false;
    }
    if (playerId == activeId)
    {
        return true;
    }
    for (const auto id : waiting)
    {
        if (id == playerId)
        {
            return true;
        }
    }
    return false;
}

// One stack in a trade window, or one line of a recipe. Repeats of an id are summed.
struct TradePiece
{
    uint16_t id{};
    uint32_t qty{};
};

// Exact recipe match, or the shortfall and the surplus. id 0 and qty 0 are ignored.
// Missing follows the recipe order. Extra is overage in that order, then ids the recipe does not use, in offer order.
struct TradeCheck
{
    bool                    match{};
    std::vector<TradePiece> missing;
    std::vector<TradePiece> extra;
};

inline auto sumPieces(const std::vector<TradePiece>& rows) -> std::vector<TradePiece>
{
    std::vector<TradePiece> out;
    for (const auto& row : rows)
    {
        if (row.id == 0 || row.qty == 0)
        {
            continue;
        }
        bool found = false;
        for (auto& have : out)
        {
            if (have.id == row.id)
            {
                have.qty += row.qty;
                found = true;
                break;
            }
        }
        if (!found)
        {
            out.push_back(row);
        }
    }
    return out;
}

inline auto checkTrade(const std::vector<TradePiece>& offered, const std::vector<TradePiece>& needed) -> TradeCheck
{
    const auto have = sumPieces(offered);
    const auto want = sumPieces(needed);
    TradeCheck out;
    const auto gotOf = [&](const uint16_t id) -> uint32_t
    {
        for (const auto& row : have)
        {
            if (row.id == id)
            {
                return row.qty;
            }
        }
        return 0;
    };
    for (const auto& need : want)
    {
        const auto got = gotOf(need.id);
        if (got < need.qty)
        {
            out.missing.push_back(TradePiece{ need.id, need.qty - got });
        }
        else if (got > need.qty)
        {
            out.extra.push_back(TradePiece{ need.id, got - need.qty });
        }
    }
    for (const auto& row : have)
    {
        bool known = false;
        for (const auto& need : want)
        {
            if (need.id == row.id)
            {
                known = true;
                break;
            }
        }
        if (!known)
        {
            out.extra.push_back(row);
        }
    }
    out.match = out.missing.empty() && out.extra.empty();
    return out;
}

enum class PayAct : uint8_t
{
    Exact, // the offer is the whole remaining recipe
    Part,  // a subset, nothing extra: take it and ask for the rest
    Bad,   // empty, over, or something the recipe does not use
};

// Distinct stacks a window would need. Quantity of one id shares a stack here; the runtime splits
// a stack that is larger than the bag allows.
inline auto tradeSlotCount(const std::vector<TradePiece>& rows) -> std::size_t
{
    return sumPieces(rows).size();
}

// One trade window holds eight item stacks. A short trade is a payment only when what is still
// owed cannot fit in that window (eight ingredients plus a crystal). A recipe that fits is Exact
// or it is declined. Empty, gil, an unknown item, or too many of a recipe item is never a payment.
inline auto offerPays(const std::vector<TradePiece>& offered, const std::vector<TradePiece>& owed) -> PayAct
{
    const auto check = checkTrade(offered, owed);
    if (!check.extra.empty() || sumPieces(offered).empty())
    {
        return PayAct::Bad;
    }
    if (check.match)
    {
        return PayAct::Exact;
    }
    if (tradeSlotCount(owed) > 8)
    {
        return PayAct::Part;
    }
    return PayAct::Bad;
}

// Stacks a crafter is holding for a player. Same player and item merge. qty 0 drops the row.
struct OwedRow
{
    uint32_t player{};
    uint16_t item{};
    uint32_t qty{};
};

inline void oweAdd(std::vector<OwedRow>& book, const uint32_t player, const uint16_t item, const uint32_t qty)
{
    if (player == 0 || item == 0 || qty == 0)
    {
        return;
    }
    for (auto& row : book)
    {
        if (row.player == player && row.item == item)
        {
            row.qty += qty;
            return;
        }
    }
    book.push_back(OwedRow{ player, item, qty });
}

inline void oweSub(std::vector<OwedRow>& book, const uint32_t player, const uint16_t item, const uint32_t qty)
{
    if (qty == 0)
    {
        return;
    }
    for (auto it = book.begin(); it != book.end(); ++it)
    {
        if (it->player != player || it->item != item)
        {
            continue;
        }
        if (it->qty > qty)
        {
            it->qty -= qty;
        }
        else
        {
            book.erase(it);
        }
        return;
    }
}

inline auto owedItemQty(const std::vector<OwedRow>& book, const uint16_t item) -> uint32_t
{
    uint32_t sum = 0;
    for (const auto& row : book)
    {
        if (row.item == item)
        {
            sum += row.qty;
        }
    }
    return sum;
}

// How many of this player's booked stacks can go out without spending another player's.
// `have` is the bag count, `bookedAll` is every player booked for this item, `mine` is this player's row.
inline auto owedOfferQty(const uint32_t have, const uint32_t bookedAll, const uint32_t mine) -> uint32_t
{
    if (have == 0 || mine == 0)
    {
        return 0;
    }
    const auto others = bookedAll > mine ? bookedAll - mine : 0;
    if (have <= others)
    {
        return 0;
    }
    const auto room = have - others;
    return room < mine ? room : mine;
}

inline auto owedFor(const std::vector<OwedRow>& book, const uint32_t player) -> std::vector<OwedRow>
{
    std::vector<OwedRow> out;
    for (const auto& row : book)
    {
        if (row.player == player && row.item != 0 && row.qty != 0)
        {
            out.push_back(row);
        }
    }
    return out;
}

inline auto craftArticle(std::string_view name) -> const char*
{
    if (name.empty())
    {
        return "a";
    }
    switch (std::tolower(static_cast<unsigned char>(name.front())))
    {
        case 'a':
        case 'e':
        case 'i':
        case 'o':
        case 'u':
            return "an";
        default:
            return "a";
    }
}

} // namespace bots::crafter
