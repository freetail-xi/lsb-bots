//
// SAGE_BOTS (job SG): a few level-75 helper cards who wear the players' linkshell (PLAYER_LS_NAME)
// and stay online. In that shell, and by tell, one of them answers a plain game question in one
// short line, and a help request (an NM camp, a quest, a mission, an escort) goes through job HH's
// flow: up to two free Sages party up, walk there the player way, and help. HH owns the parser and
// the help rows; this file only reads the shell, picks the words, and flags the rows.
// SAGE_BOTS false: no row is flagged or read, no pearl, no answers.
//

#include "bots.h"

#include "common/database.h"
#include "common/logging.h"

#include "map/entities/char_entity.h"
#include "map/enums/chat_message_type.h"
#include "map/utils/zoneutils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace bots
{

namespace
{

std::set<uint32> sageChars;

// Said once per player and line in this window: "all busy", "too low", and the same question twice.
std::unordered_map<std::string, timer::time_point> gSaid;
uint32                                             gNextAnswer = 0;

constexpr auto kOnceFor   = std::chrono::minutes(30);
constexpr auto kAnswerFor = std::chrono::minutes(2);

// Jobs that help a low player: WHM, RDM, THF, PLD, BRD, NIN.
constexpr std::array<uint8, 6> kHelperJobs = { 3, 5, 6, 7, 10, 13 };

// Where a full helper logs in: the three nation cities and three Jeuno zones, so six Sages still have a city each.
constexpr std::array<uint16, 6> kSageCities = { 245, 235, 230, 241, 244, 243 }; // Lower Jeuno, Bastok Markets, S. San d'Oria, Windurst Woods, Upper Jeuno, Ru'Lude

auto helperJob(const uint8 job) -> bool
{
    return std::ranges::find(kHelperJobs, job) != kHelperJobs.end();
}

auto has(const std::string& line, const std::string_view word) -> bool
{
    return line.find(word) != std::string::npos;
}

// Whole words, so "lv" is not the start of "elvaan".
auto word(const std::string& line, const std::string_view w) -> bool
{
    std::size_t at = 0;
    while ((at = line.find(w, at)) != std::string::npos)
    {
        const auto end = at + w.size();
        if ((at == 0 || line[at - 1] == ' ') && (end == line.size() || line[end] == ' '))
        {
            return true;
        }
        at = end;
    }
    return false;
}

auto startsWith(const std::string& line, const std::string_view word) -> bool
{
    return line.rfind(word, 0) == 0 && (line.size() == word.size() || line[word.size()] == ' ');
}

// True the first time inside the window for this key. Old keys are swept when the map grows.
auto firstTime(const std::string& key, const std::chrono::minutes window) -> bool
{
    const auto now = timer::now();
    if (const auto it = gSaid.find(key); it != gSaid.end() && now < it->second)
    {
        return false;
    }
    if (gSaid.size() > 128)
    {
        std::erase_if(gSaid, [&](const auto& row) { return now >= row.second; });
    }
    gSaid[key] = now + window;
    return true;
}

auto shellKindMatches(const uint8 heard, const uint8 worn) -> bool
{
    if (worn == MESSAGE_LINKSHELL)
    {
        return heard == MESSAGE_LINKSHELL || heard == MESSAGE_NS_LINKSHELL;
    }
    if (worn == MESSAGE_LINKSHELL2)
    {
        return heard == MESSAGE_LINKSHELL2 || heard == MESSAGE_NS_LINKSHELL2;
    }
    return false;
}

auto firstNumber(const std::string& line) -> int
{
    int  value = 0;
    bool seen  = false;
    for (const char c : line)
    {
        if (std::isdigit(static_cast<unsigned char>(c)))
        {
            seen  = true;
            value = value * 10 + (c - '0');
            if (value > 99)
            {
                return 0;
            }
        }
        else if (seen)
        {
            break;
        }
    }
    return seen ? value : 0;
}

// "Bastok 2-3", "mission 2 3" after the fold drops the dash.
auto namesMission(const std::string& line) -> bool
{
    // "(subjob)" is the item-walk label that used to be "(mission)". The fold drops the parentheses.
    if (has(line, "mission") || has(line, "(subjob)") || word(line, "subjob") || has(line, "rank"))
    {
        return true;
    }
    for (const auto* nation : { "bastok ", "sandoria ", "san doria ", "windurst ", "windy " })
    {
        const auto at = line.find(nation);
        if (at == std::string::npos)
        {
            continue;
        }
        const auto rest = at + std::string_view(nation).size();
        if (rest < line.size() && std::isdigit(static_cast<unsigned char>(line[rest])))
        {
            return true;
        }
    }
    return false;
}

auto namesEscort(const std::string& line) -> bool
{
    return has(line, "escort") || has(line, "take me to") || has(line, "walk me to") || has(line, "get me to") || has(line, "help me get to");
}

auto namesQuest(const std::string& line) -> bool
{
    return has(line, "quest");
}

// HH's phrases, plus the camp words HH does not list ("help camp", "help me camp").
auto asksHelp(const std::string& line) -> bool
{
    if (huntAsk(line))
    {
        return true;
    }
    if (has(line, "help me find") || has(line, "help find"))
    {
        return false;
    }
    return has(line, "help camp") || has(line, "help me camp") || has(line, "help me with") || has(line, "help me get") || namesEscort(line);
}

auto smallTalk(const std::string& line) -> bool
{
    for (const auto* phrase : { "how are you", "how r u", "how are u", "hows it going", "how's it going", "whats up", "what's up", "who are you" })
    {
        if (has(line, phrase))
        {
            return true;
        }
    }
    return false;
}

auto asksQuestion(const std::string& raw, const std::string& line) -> bool
{
    if (line.empty() || smallTalk(line))
    {
        return false;
    }
    for (const auto* word : { "where", "wheres", "where's", "how", "hows", "what", "whats", "what's", "which", "when", "anyone know", "does anyone know",
                              "do you know", "is there" })
    {
        if (startsWith(line, word))
        {
            return true;
        }
    }
    return raw.find('?') != std::string::npos && (has(line, "where") || has(line, "how do") || has(line, "how to") || has(line, "what level"));
}

auto prettyZone(const std::string& name) -> std::string
{
    auto out = prettyName(name);
    std::ranges::replace(out, '_', ' ');
    return out;
}

// Short facts from the bot's own tables, checked against bg-wiki and the server scripts. Empty: not covered.
auto answerFor(const std::string& line) -> std::string
{
    if (has(line, "chocobo"))
    {
        // bot_route.cpp kStables (rental_chocobo.lua); Brutus's quest from bg-wiki.
        return "chocobo stables: Southern San d'Oria, Bastok Mines, Windurst Woods, and Upper, Lower and Port Jeuno. "
               "you need a chocobo license first: Chocobo's Wounds from Brutus in Upper Jeuno, level 20";
    }
    if (has(line, "subjob") || has(line, "sub job") || has(line, "support job") || word(line, "sj"))
    {
        // bot_job_data.h bots::sq (The Old Lady, Elder Memories).
        return "subjob at level 18: The Old Lady from Vera in Mhaura, or Elder Memories from Isacio in Selbina";
    }
    if (has(line, "airship"))
    {
        return "airships run from Port Jeuno to San d'Oria, Bastok and Windurst. the pass: nation mission 4-1, then Kam'lanaut in Ru'Lude Gardens, "
               "or 500,000 gil from Derrick in Lower Jeuno";
    }
    const bool where = has(line, "where") || has(line, "best place") || has(line, "good place");
    const bool level = has(line, "level") || word(line, "lvl") || word(line, "lv") || word(line, "exp") || word(line, "xp") || has(line, "camp");
    if (where && level)
    {
        // findCamps / campZoneNames: the camp table the bots level from.
        const int at = firstNumber(line);
        if (at >= 1 && at <= 75)
        {
            const auto zones = campZoneNames(static_cast<uint8>(at), 3);
            if (!zones.empty())
            {
                std::string list;
                for (std::size_t i = 0; i < zones.size(); ++i)
                {
                    list += (i == 0 ? "" : i + 1 == zones.size() ? " or " : ", ") + prettyZone(zones[i]);
                }
                return fmt::format("at {} try {}", at, list);
            }
        }
    }
    // The endgame groups, with the leader each one keeps in this shell.
    const auto lead = [](const uint8 group) -> std::string
    {
        const auto name = shellLeaderName(group);
        return name.empty() ? std::string{} : fmt::format(" (ask {})", name);
    };
    if (has(line, "keystone"))
    {
        return fmt::format("Keystone is a Bastok endgame group: Dynamis, Sky and Sea{}", lead(1));
    }
    if (has(line, "yamato"))
    {
        return fmt::format("Yamato is a Japanese-speaking endgame group from San d'Oria: Dynamis, Sky and Sea, Japanese only{}", lead(2));
    }
    if (has(line, "famiglia"))
    {
        return fmt::format("Famiglia is a Windurst endgame group: Dynamis, Sky and Sea{}", lead(3));
    }
    if (has(line, "harem") || has(line, "hnm") || has(line, "fafnir") || has(line, "behemoth") || has(line, "adamantoise"))
    {
        return fmt::format("Vana'diel's Harem camps the HNM kings out of Jeuno. tell one 'tell me when Fafnir's up' or 'reserve <item>'{}", lead(4));
    }
    if (has(line, "endgame") || has(line, "dynamis") || has(line, "linkshells") || has(line, "groups"))
    {
        return "the endgame groups: Keystone (Bastok), Yamato (San d'Oria, Japanese only), Famiglia (Windurst) and Vana'diel's Harem (Jeuno, HNM kings). "
               "their leaders are in this shell";
    }
    // What this shell is, and what a Sage does.
    if (has(line, "linkshell") || word(line, "ls") || has(line, "shell") || has(line, "waypoint") || has(line, "what do you do") ||
        has(line, "what is this") || has(line, "what's this") || has(line, "whats this") || has(line, "who are you"))
    {
        return "Waypoint is the players' help shell. ask about camps for your level, subjobs, the chocobo license or the airship pass, "
               "or ask for help with a quest, mission, escort or NM and a Sage will come. the endgame group leaders are here too";
    }
    return {};
}

auto sagesOnline(const std::vector<Bot>& online) -> std::vector<uint32>
{
    std::vector<uint32> ids;
    for (const auto& bot : online)
    {
        if (sageBot(bot) && !bot.leaving && bot.entity() != nullptr)
        {
            ids.push_back(bot.charId);
        }
    }
    return ids;
}

// In the shell when the Sage wears it and the line came from there; otherwise a tell.
void reply(const Bot& bot, const CCharEntity* player, const bool shell, const std::string& text)
{
    if (shell)
    {
        if (const auto kind = playerShellKind(bot.entity()); kind != 0)
        {
            shellSay(bot, kind, text);
            return;
        }
    }
    tell(bot, player->getName(), text);
}

} // namespace

void registerSageChar(const uint32 charId)
{
    sageChars.insert(charId);
}

auto isSageChar(const uint32 charId) -> bool
{
    return sageChars.contains(charId);
}

auto sageBot(const Bot& bot) -> bool
{
    return sageBotsOn() && isSageChar(bot.charId);
}

auto sageCity(const xi::ZoneId zone) -> bool
{
    return std::ranges::find(kSageCities, static_cast<uint16>(zone)) != kSageCities.end();
}

// A Sage at 75 stays a helper: no pool party, no party meet. Under 75 it levels like any pool bot.
auto sageFull(const Bot& bot) -> bool
{
    const auto* PChar = bot.entity();
    return sageBot(bot) && PChar != nullptr && PChar->GetMLevel() >= 75;
}

void flagSages(std::vector<PoolEntry>& pool)
{
    if (!sageBotsOn())
    {
        return;
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS sage tinyint(1) unsigned NOT NULL DEFAULT 0");
    }

    // The card is the job the bot is heading for; the level is the character's live one.
    struct Row
    {
        bool  sage{};
        uint8 job{};
        uint8 level{};
    };
    std::map<uint32, Row> rows;
    if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT p.charid, p.sage, p.job, p.level, p.card_job, p.card_level, COALESCE(s.mlvl, p.level) AS live FROM bot_pool p "
                                "LEFT JOIN char_stats s ON s.charid = p.charid WHERE p.enabled = 1 AND p.key_bot = 0");
    }()))
    {
        while (rset->next())
        {
            Row        row;
            const auto card = rset->get<uint8>("card_job");
            row.sage        = rset->get<uint8>("sage") != 0;
            row.job         = card != 0 ? card : rset->get<uint8>("job");
            // The live level, not the card: a level-75 card on a level-40 character is a pool bot still levelling,
            // and as a Sage it went questing out of the cities (Dunstan, Grond, Hrigg on the test server).
            row.level       = static_cast<uint8>(std::min<uint32>(rset->get<uint32>("live"), 255));
            rows[rset->get<uint32>("charid")] = row;
        }
    }

    const auto citizens = citizenIds(pool);
    const auto want     = static_cast<std::size_t>(sageBotsOnline());
    std::size_t have    = 0;
    // A row flagged from its card level before the live-level pick is released, outside FRESH_START (where every
    // Sage is levelling on purpose).
    std::vector<uint32> release;
    for (auto& entry : pool)
    {
        const auto row = rows.find(entry.charId);
        if (entry.cohort == 0 && row != rows.end() && row->second.sage && !citizens.contains(entry.charId))
        {
            if (row->second.level < 75 && !freshStartOn())
            {
                release.push_back(entry.charId);
                row->second.sage = false;
                entry.sage       = false;
                continue;
            }
            entry.sage = true;
            ++have;
        }
    }
    if (!release.empty())
    {
        bots::BotDbTimer t;
        db::transaction([&]() { db::executeBulk("UPDATE bot_pool SET sage = 0 WHERE charid = ?", release, [](const uint32 id) { return std::make_tuple(id); }); });
        ShowInfoFmt("bots: {} sage rows released (live level under 75)", release.size());
    }

    // Varied jobs: one of each helper job in turn, by name so a restart picks the same rows.
    // Too few level-75 helper cards (the test pool had one): any other level-75 card fills the rest.
    std::vector<PoolEntry*> open;
    std::vector<PoolEntry*> spare;
    for (auto& entry : pool)
    {
        const auto row = rows.find(entry.charId);
        if (entry.sage || entry.cohort != 0 || entry.keyBot || entry.charId == 0 || citizens.contains(entry.charId) || row == rows.end() ||
            row->second.level < 75)
        {
            continue;
        }
        (helperJob(row->second.job) ? open : spare).push_back(&entry);
    }
    std::ranges::sort(open, [](const PoolEntry* a, const PoolEntry* b) { return a->name < b->name; });
    std::ranges::sort(spare, [](const PoolEntry* a, const PoolEntry* b) { return a->name < b->name; });

    std::map<uint8, std::size_t> jobs;
    for (const auto& entry : pool)
    {
        if (entry.sage)
        {
            ++jobs[rows[entry.charId].job];
        }
    }
    std::vector<PoolEntry*> picked;
    const auto pickFrom = [&](const std::vector<PoolEntry*>& list)
    {
        while (have + picked.size() < want)
        {
            PoolEntry*  best  = nullptr;
            std::size_t fewest = 0;
            for (auto* entry : list)
            {
                if (std::ranges::find(picked, entry) != picked.end())
                {
                    continue;
                }
                const auto n = jobs[rows[entry->charId].job];
                if (best == nullptr || n < fewest)
                {
                    best   = entry;
                    fewest = n;
                }
            }
            if (best == nullptr)
            {
                break;
            }
            picked.push_back(best);
            ++jobs[rows[best->charId].job];
        }
    };
    pickFrom(open);
    pickFrom(spare);

    if (!picked.empty())
    {
        std::vector<uint32> ids;
        for (const auto* entry : picked)
        {
            ids.push_back(entry->charId);
        }
        if (!([&]
              {
                  bots::BotDbTimer t;
                  return db::transaction([&]()
                                         { db::executeBulk("UPDATE bot_pool SET sage = 1 WHERE charid = ? AND key_bot = 0", ids,
                                                           [](const uint32 id) { return std::make_tuple(id); }); });
              }()))
        {
            ShowErrorFmt("bots: could not flag sages");
            picked.clear();
        }
    }
    for (auto* entry : picked)
    {
        entry->sage = true;
        ShowInfoFmt("bots: sage {} (card job {} {})", entry->name, static_cast<int>(rows[entry->charId].job), static_cast<int>(rows[entry->charId].level));
    }

    std::size_t count = 0;
    for (const auto& entry : pool)
    {
        if (entry.sage)
        {
            registerSageChar(entry.charId);
            ++count;
        }
    }
    if (count < want)
    {
        ShowWarningFmt("bots: {} sages flagged, SAGE_BOTS_ONLINE wants {} (no more level-75 cards in the pool)", count, want);
    }
}

auto sageLoginPlace(const std::vector<Bot>& online, const uint8 level) -> std::optional<Place>
{
    // Under 75 a Sage levels the player way: the ordinary login decides where.
    if (level < 75)
    {
        return std::nullopt;
    }
    std::map<uint16, int> here;
    for (const auto& bot : online)
    {
        const auto* PChar = bot.entity();
        if (!sageBot(bot) || PChar == nullptr)
        {
            continue;
        }
        const auto zone = PChar->loc.zone != nullptr ? PChar->getZone() : PChar->loc.destination;
        ++here[static_cast<uint16>(zone)];
    }
    std::optional<Place> best;
    int                  fewest = 0;
    for (const auto id : kSageCities)
    {
        const auto zone = static_cast<xi::ZoneId>(id);
        if (!zoneLocal(zone) || zoneutils::GetZone(zone) == nullptr)
        {
            continue;
        }
        const int n = here[id];
        if (best && n >= fewest)
        {
            continue;
        }
        if (const auto spot = homeSpot(zone))
        {
            best   = Place{ zone, *spot };
            fewest = n;
        }
    }
    return best;
}

void noteSageChat(std::vector<Bot>& online, const std::set<std::string>& botNames)
{
    if (!sageBotsOn())
    {
        return;
    }
    forgetOfflineHelpers(online);

    // One row per line. A shell line is heard by every Sage who wears it.
    struct Line
    {
        char                kind{}; // 'l' shell, 't' tell, 's' say or party (thanks only)
        uint8               raw{};
        std::string         from;
        std::string         text;
        std::vector<uint32> heard;
    };
    std::map<std::string, Line> lines;
    // Sages hear a shell line on different ticks (another zone, another tick's chat drain). Each tick only
    // de-duplicated its own copies, so a Sage that heard it a tick later answered again: several Sages
    // replied to one line on the test server. An answered shell line is remembered for 30 seconds.
    static std::map<std::string, timer::time_point> answered;
    const auto                                      now = timer::now();
    std::erase_if(answered, [&](const auto& row) { return now - row.second > std::chrono::seconds(30); });
    std::set<std::string>                           late;
    for (auto& bot : online)
    {
        if (!sageBot(bot) || bot.heard.empty())
        {
            continue;
        }
        const auto worn = playerShellKind(bot.entity());
        for (const auto& heard : bot.heard)
        {
            if (heard.from.empty() || heard.from == bot.name)
            {
                continue;
            }
            char kind = 0;
            if (shellKindMatches(heard.kind, worn))
            {
                kind = 'l';
            }
            else if (heard.kind == MESSAGE_TELL)
            {
                kind = 't';
            }
            else if (heard.kind == MESSAGE_SAY || heard.kind == MESSAGE_NS_SAY || heard.kind == MESSAGE_PARTY || heard.kind == MESSAGE_NS_PARTY)
            {
                // Only a thanks or a done from someone a Sage is helping. Checked before any name lookup.
                if (!huntThanks(huntFold(heard.text)))
                {
                    continue;
                }
                kind = 's';
            }
            else if (huntHelpFixOn() && (isShout(heard.kind) || heard.kind == MESSAGE_YELL))
            {
                // A shout or yell reaches hunt help only when it is a hunt ask (lfm, slay, help me hunt).
                if (!asksHelp(huntFold(heard.text)))
                {
                    continue;
                }
                kind = 'h';
            }
            else
            {
                continue;
            }
            // A tell is to one Sage. A shell or a say line is the same line for every Sage who heard it.
            const auto key = kind == 't' ? fmt::format("t|{}|{}|{}", bot.charId, heard.from, heard.text) : fmt::format("{}|{}|{}", kind, heard.from, heard.text);
            if (kind != 't' && answered.contains(key))
            {
                late.insert(key);
                continue;
            }
            auto&      row = lines[key];
            if (row.text.empty())
            {
                row.kind = kind;
                row.raw  = heard.kind;
                row.from = heard.from;
                row.text = heard.text;
            }
            row.heard.push_back(bot.charId);
        }
    }
    std::set<std::string> taken = late;

    const auto            sages = sagesOnline(online);
    for (const auto& [key, row] : lines)
    {
        if (botNames.contains(row.from))
        {
            if (row.kind == 'l')
            {
                taken.insert(key);
            }
            continue;
        }
        auto* player = zoneutils::GetCharByName(row.from);
        if (player == nullptr || isPoolChar(player->id))
        {
            // Another bot in the shell. Sages do not chat back.
            if (row.kind == 'l')
            {
                taken.insert(key);
            }
            continue;
        }
        const bool shell  = row.kind == 'l';
        const auto folded = huntFold(row.text);
        const auto first  = std::ranges::find(online, row.heard.front(), &Bot::charId);
        if (first == online.end())
        {
            continue;
        }

        if (huntThanks(folded))
        {
            // A thanks from someone nobody is helping stays for ordinary chat, except in the shell.
            const bool helped = thankHelpers(online, player, row.kind == 't' ? static_cast<uint8>(MESSAGE_TELL) : row.raw);
            if (helped || shell)
            {
                taken.insert(key);
            }
            continue;
        }
        if (row.kind == 's')
        {
            continue;
        }

        if (const auto invite = huntInviteAnswer(online, player, folded); !invite.line.empty())
        {
            const auto speaker = std::ranges::find(online, invite.lead, &Bot::charId);
            if (speaker != online.end())
            {
                reply(*speaker, player, shell, invite.line);
            }
            taken.insert(key);
            continue;
        }

        const bool bare       = huntHelpFixOn() && !huntBareAlias(folded).empty();
        const bool whichReply = huntHelpFixOn() && huntWhichNmOpen(player->id) && !huntBareFollow(folded, player).empty();
        const bool needsNm    = huntHelpFixOn() && huntNeedsNm(folded);
        // An escort, mission or quest ask needs no NM name: the needsNm gate is only for hunt-style lines.
        // HUNTHELP_FIX: "this nm here" / "this one here" count as named, so parseTarget still resolves them.
        // Switch off: needsNm is false, and the later terms are not read.
        const bool looseNamed = !needsNm || huntLineNamesNm(folded, player) || huntWantsHere(folded) || namesEscort(folded) ||
                                 namesMission(folded) || namesQuest(folded);
        // "anyone up for helping me with crafting" is an extra ask and names nothing. A classic
        // "someone help" line is not this gate. Switch off: extraAsk is false.
        // Quest, mission, and escort are whole words here. namesQuest matches inside "request".
        const bool namedCue = huntLineNamesNm(folded, player) || huntWantsHere(folded) ||
                              (huntHelpFixOn() && (huntDescribedPlace(folded) || huntFollowCue(folded)));
        const bool extraOk = huntExtraRowOk(huntHelpFixOn() && huntExtraAsk(folded), huntClassicAsk(folded), namedCue);
        if ((asksHelp(folded) || bare || whichReply) && (looseNamed || whichReply) && extraOk)
        {
            const bool escort  = namesEscort(folded);
            const bool mission = !escort && namesMission(folded);
            const bool quest   = !escort && !mission && namesQuest(folded);
            const bool follow  = escort || mission || quest;
            std::string what   = "that";
            if (escort)
            {
                what = "the escort";
            }
            else if (mission)
            {
                what = "the mission";
            }
            else if (quest)
            {
                what = "the quest";
            }
            // A tell may be answered by any free Sage. The one told speaks if nobody is free.
            auto offer = sageOffer(online, player, folded, sages, follow, what, row.raw);
            if (bare && !asksHelp(folded) && !offer.retarget && !offer.status && !offer.taken && !offer.already && offer.ask.empty() && !offer.tooLow)
            {
                continue;
            }
            if (!offer.ask.empty())
            {
                huntNoteWhichNm(player->id);
                reply(*first, player, shell, offer.ask);
                ShowInfoFmt("bots: sage {} asks {} which nm ({})", first->name, player->getName(), offer.ask);
                taken.insert(key);
                continue;
            }
            if ((offer.retarget || offer.status) && offer.lead != nullptr && !offer.say.empty())
            {
                reply(*offer.lead, player, shell, offer.say);
                ShowInfoFmt("bots: sage {} answers {} ({})", offer.lead->name, player->getName(), offer.say);
            }
            else if (offer.taken && offer.lead != nullptr)
            {
                std::string line;
                if (huntHelpFixOn())
                {
                    bool held = false;
                    if (offer.lead->entity() != nullptr)
                    {
                        held = invitesHeld(*offer.lead);
                    }
                    const bool withHelper = huntPartyWith(offer.lead->entity(), player->id);
                    const bool willInvite = offer.invite && !held;
                    const bool inParty    = huntAskerInOtherParty(player->PParty != nullptr, withHelper);
                    const bool refused    = invitesRefused(player->id);
                    line = huntOfferLine(offer.what, willInvite, inParty, refused, withHelper);
                    huntClearWhichNm(player->id);
                }
                else if (offer.invite)
                {
                    line = fmt::format("I can help with {}, inviting you", offer.what);
                }
                else
                {
                    line = fmt::format("I can help with {}, on my way", offer.what);
                }
                reply(*offer.lead, player, shell, line);
                ShowInfoFmt("bots: sage {} answers {}'s help request ({})", offer.lead->name, player->getName(), offer.what);
            }
            else if (offer.already)
            {
                // Already helped. HH's retarget covers a new NM name on say or shout; the shell needs no second answer.
            }
            else if (offer.tooLow && offer.lead != nullptr)
            {
                if (firstTime(fmt::format("low:{}:{}", player->id, folded), kOnceFor))
                {
                    const auto* PSage = offer.lead->entity();
                    const auto  level = PSage != nullptr ? static_cast<int>(PSage->GetMLevel()) : 0;
                    reply(*offer.lead, player, shell, huntTooLowLine(level));
                    ShowInfoFmt("bots: sage {} is too low to help {}", offer.lead->name, player->getName());
                }
            }
            else if (firstTime(fmt::format("busy:{}:{}", player->id, folded), kOnceFor))
            {
                reply(*first, player, shell, "all busy right now, try again in a bit");
                ShowInfoFmt("bots: sage {} tells {} all sages are busy", first->name, player->getName());
            }
            taken.insert(key);
            continue;
        }

        if (asksQuestion(row.text, folded))
        {
            if (firstTime(fmt::format("q:{}:{}", player->id, folded), kAnswerFor))
            {
                // One Sage answers: the one told, or the next in turn among those who heard the shell.
                const Bot* speaker = &*first;
                if (shell && row.heard.size() > 1)
                {
                    const auto pick = row.heard[gNextAnswer++ % row.heard.size()];
                    if (const auto it = std::ranges::find(online, pick, &Bot::charId); it != online.end())
                    {
                        speaker = &*it;
                    }
                }
                auto answer = answerFor(folded);
                if (answer.empty())
                {
                    answer = "not sure, try bg-wiki";
                }
                reply(*speaker, player, shell, answer);
                ShowInfoFmt("bots: sage {} answers {}: {}", speaker->name, player->getName(), answer);
            }
            taken.insert(key);
            continue;
        }

        // Anything else said in the shell is left alone: no persona chatter. A tell stays for ordinary chat.
        if (shell)
        {
            taken.insert(key);
        }
    }

    for (const auto& key : taken)
    {
        if (!key.starts_with("t|"))
        {
            answered.try_emplace(key, now);
        }
    }
    for (auto& bot : online)
    {
        if (bot.heard.empty())
        {
            continue;
        }
        const bool sage = sageBot(bot);
        const bool lead = !sage && shellLeader(bot.charId);
        const auto worn = sage || lead ? playerShellKind(bot.entity()) : uint8{ 0 };
        std::erase_if(bot.heard, [&](const Heard& heard)
        {
            // Every shell line leaves a Sage's chat queue: the Sage answer above is the only reply in the players'
            // shell. Left in, each Sage's ordinary chat answered it too, in its own words.
            if (sage && shellKindMatches(heard.kind, worn))
            {
                return true;
            }
            // A group leader in the players' shell listens; it answers only a line that names it.
            if (lead && shellKindMatches(heard.kind, worn))
            {
                return lowerCase(heard.text).find(lowerCase(bot.name)) == std::string::npos;
            }
            if (heard.kind == MESSAGE_TELL)
            {
                return taken.contains(fmt::format("t|{}|{}|{}", bot.charId, heard.from, heard.text));
            }
            if (heard.kind == MESSAGE_SAY || heard.kind == MESSAGE_NS_SAY || heard.kind == MESSAGE_PARTY || heard.kind == MESSAGE_NS_PARTY)
            {
                return taken.contains(fmt::format("s|{}|{}", heard.from, heard.text));
            }
            if (isShout(heard.kind) || heard.kind == MESSAGE_YELL)
            {
                return taken.contains(huntShoutKey(heard.from, heard.text));
            }
            return false;
        });
    }
}

} // namespace bots
