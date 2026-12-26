//
// CRAFTER_BOTS: one master crafter per craft, standing in Lower Jeuno, answering a real player's
// shout. CRAFTER_BOTS false: nothing is flagged, nobody answers, nobody is granted a kit.
// CRAFTER_FREE (default true while the bots are on) grants the materials. False: the player trades
// the recipe's materials and crystal, the crafter synths, and trades the result back.
//

#include "bots.h"

#include "bot_crafter.h"
#include "bot_npc_reach.h"
#include "bot_route.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/utils.h"

#include "map/entities/char_entity.h"
#include "map/items.h"
#include "map/items/craft_state.h"
#include "map/items/transactions/synth.h"
#include "map/packets/c2s/0x032_trade_req.h"
#include "map/packets/c2s/0x033_trade_res.h"
#include "map/packets/c2s/0x034_trade_list.h"
#include "map/packets/s2c/0x022_item_trade_res.h"
#include "map/packets/s2c/0x023_item_trade_list.h"
#include "map/universal_container.h"
#include "map/utils/charutils.h"
#include "map/utils/itemutils.h"
#include "map/utils/synthutils.h"
#include "map/utils/zoneutils.h"

#include <cstddef>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace bots
{

namespace
{

constexpr auto kGiveUp = std::chrono::minutes(5);
constexpr auto kTradeConfirm = std::chrono::seconds(60); // Grok merge fix round (agy #2)
constexpr float kTradeRange = 6.0f;
constexpr float kArrive = 4.0f;
constexpr uint8 kPhaseMats = 0;
constexpr uint8 kPhaseSynth = 1;
constexpr uint8 kPhaseWait = 2;
constexpr uint8 kPhaseHand = 3;

constexpr std::array<uint16, 8> kKeyItem = { 1988, 1996, 2003, 2012, 2019, 2027, 2039, 2044 };
constexpr std::array<const char*, 8> kCrystal = {
    "wind_crystal", "fire_crystal", "fire_crystal", "earth_crystal", "dark_crystal", "wind_crystal", "water_crystal", "fire_crystal",
};
constexpr std::array<const char*, 8> kWay = {
    "way of the carpenter", "way of the blacksmith", "way of the goldsmith", "way of the weaver",
    "way of the tanner",    "way of the boneworker", "way of the alchemist",  "way of the culinarian",
};

// Body, hands, ring, waist. A craft with no such piece on this server has a null.
constexpr std::array<std::array<const char*, 4>, 8> kGear = { {
    { "carpenters_apron", "carpenters_gloves", "carpenters_ring", "carpenters_belt" },
    { "blacksmiths_apron", nullptr, "smiths_ring", "blacksmiths_belt" },
    { "goldsmiths_apron", nullptr, "goldsmiths_ring", "goldsmiths_belt" },
    { "weavers_apron", nullptr, nullptr, "weavers_belt" },
    { "tanners_apron", "tanners_gloves", "tanners_ring", "tanners_belt" },
    { "boneworkers_apron", nullptr, nullptr, "boneworkers_belt" },
    { "alchemists_apron", nullptr, "alchemists_ring", "alchemists_belt" },
    { "culinarians_apron", nullptr, nullptr, "culinarians_belt" },
} };

struct SpotDef
{
    float x;
    float y;
    float z;
    uint8 rot;
};

// Lower Jeuno, spread around the auction house so eight crafters are not on one tile.
constexpr std::array<SpotDef, 8> kSpot = { {
    { -22.0f, -0.10f, -26.0f, 0 },
    { -17.0f, -0.10f, -26.0f, 0 },
    { -12.0f, -0.10f, -26.0f, 0 },
    { -7.0f, -0.10f, -26.0f, 0 },
    { -22.0f, -0.10f, -36.0f, 128 },
    { -17.0f, -0.10f, -36.0f, 128 },
    { -12.0f, -0.10f, -36.0f, 128 },
    { -7.0f, -0.10f, -36.0f, 128 },
} };

constexpr const char* kMeet = "Lower Jeuno, by the auction house";

std::unordered_set<uint32>            gChars;
std::unordered_map<uint32, uint8>     gCraftOf; // 0..7
std::unordered_set<uint32>            gReady;
std::unordered_map<uint32, timer::time_point> gKitNext;
std::unordered_set<uint32>            gBagSaid; // Grok merge fix round (agy #9): full bag logged once until there is room again

struct Request
{
    uint32            playerId{};
    std::string       player;
    std::string       item;
    uint32            recipeId{};
    uint16            result{};
    uint16            crystal{};
    uint16            ingredient[8]{};
    uint32            keyItem{};
    uint8             phase{ kPhaseMats };
    bool              matsDone{};
    bool              coming{};
    bool              tradeAsked{};
    bool              tradeMade{};
    bool              sawSynth{};
    uint16            madeId{};
    uint8             madeSlot{};
    uint32            madeQty{ 1 };
    uint32            madeHave{};
    timer::time_point deadline{};
    timer::time_point askedAt{};
    timer::time_point matsNext{};
    timer::time_point synthNext{};
    timer::time_point tradeAt{};  // Grok merge fix round (agy #2): when the item went into the open window
    bool              tradeCancel{}; // the unconfirmed window was cancelled and the player told
    bool              bagFull{};  // Grok merge fix round (agy #9): no room for the materials; the request ends at once
    bool              matsSaid{}; // the "materials did not land" stall is logged once per request
    bool              paid{};     // the player trades the materials. false keeps the grant path
    bool              returning{}; // a broken synth: trade back what survived
    bool              playerMade{}; // the player confirmed the materials trade
    bool              handSpoil{};  // the player put an item or gil into a hand-off or a return
    bool              repeatTold{}; // one tell when they shout for a different item while this request is in
    std::string       returnWhy;    // why the hand-back started, so the closing tell matches
    std::array<crafter::TradePiece, 9> offer{};
    std::vector<crafter::TradePiece>   baseline; // held counts of the recipe, before the trade landed
    uint32            returnHave{}; // sum of recipe stacks before the return trade
};

struct Board
{
    std::optional<Request>   active;
    std::vector<Request>     waiting;
};

std::unordered_map<uint32, Board> gBoard;

constexpr int kOweMax = 64;

// A hand-back that is in progress for stacks already booked to a player. The debt itself is gOwed.
struct OweLive
{
    uint32            playerId{};
    bool              tradeMade{};
    bool              tradeAsked{};
    bool              spoil{};
    timer::time_point tradeAt{};
    timer::time_point askedAt{};
    std::vector<crafter::TradePiece> before{}; // bag counts of the owed ids when the window was filled
};

std::unordered_map<uint32, std::vector<crafter::OwedRow>> gOwed;
std::unordered_set<uint32>                                gOweLoaded;
std::unordered_map<uint32, std::string>                   gOweName;
std::unordered_map<uint32, std::unordered_set<uint32>>    gOweTold;
std::unordered_map<uint32, OweLive>                       gOweLive;

auto spotPos(const uint8 craft) -> position_t
{
    if (const auto moved = npcReachFixOn() ? npcreach::crafterSpot(craft) : std::nullopt)
    {
        return position_t{ moved->x, moved->y, moved->z, 0, moved->rot };
    }
    const auto& row = kSpot[craft];
    return position_t{ row.x, row.y, row.z, 0, row.rot };
}

auto skillTenths() -> uint16
{
    const auto common = settings::get<uint16>("map.CRAFT_COMMON_CAP");
    const auto spec   = settings::get<uint16>("map.CRAFT_SPECIALIZATION_POINTS");
    int        tenths = static_cast<int>(common) + static_cast<int>(spec);
    if (tenths < 100)
    {
        tenths = 100;
    }
    if (tenths > 1600)
    {
        tenths = 1600;
    }
    int rank = 0;
    while (rank < 15 && (rank + 1) * 100 < tenths)
    {
        ++rank;
    }
    if ((rank + 1) * 100 < tenths)
    {
        tenths = (rank + 1) * 100;
    }
    return static_cast<uint16>(tenths);
}

auto skillRankFor(const uint16 tenths) -> uint8
{
    int rank = 0;
    while (rank < 15 && (rank + 1) * 100 < static_cast<int>(tenths))
    {
        ++rank;
    }
    return static_cast<uint8>(rank);
}

auto itemLabel(const uint16 id) -> std::string
{
    if (const auto* row = xi::items::lookup(id); row != nullptr)
    {
        return prettyName(row->getName());
    }
    return fmt::format("item {}", id);
}

auto heldCount(CCharEntity* PChar, const uint16 itemId) -> uint32
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr || itemId == 0)
    {
        return 0;
    }
    uint32 count = 0;
    for (uint8 slot = 1; slot <= bag->GetSize(); ++slot)
    {
        const auto* row = bag->GetItem(slot);
        if (row != nullptr && row->getID() == itemId)
        {
            count += row->getQuantity();
        }
    }
    return count;
}

auto findSlot(CCharEntity* PChar, const uint16 itemId) -> int
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr || itemId == 0)
    {
        return -1;
    }
    for (uint8 slot = 1; slot <= bag->GetSize(); ++slot)
    {
        const auto* row = bag->GetItem(slot);
        if (row != nullptr && row->getID() == itemId && !row->isBusy() && row->getQuantity() > 0)
        {
            return slot;
        }
    }
    return -1;
}

auto sameZone(CCharEntity* PChar, const uint32 playerId) -> CCharEntity*
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || playerId == 0)
    {
        return nullptr;
    }
    auto* player = zoneutils::GetChar(playerId);
    if (player == nullptr || player->loc.zone == nullptr || player->getZone() != PChar->getZone())
    {
        return nullptr;
    }
    return player;
}

auto idOf(const char* name) -> uint16
{
    if (name == nullptr || name[0] == '\0')
    {
        return 0;
    }
    const auto id = xi::items::lookupIdByName(name);
    if (!id)
    {
        return 0;
    }
    return *id;
}

void logGrant(const Bot& bot, const std::string& what)
{
    ShowInfoFmt("bots: {} granted {} (unblock: crafter setup)", bot.name, what);
}

auto scriptOk(sol::state& lua, const std::string& script, const std::string& name) -> bool
{
    const auto result = lua.safe_script(script, sol::script_pass_on_error);
    if (result.valid())
    {
        return true;
    }
    const sol::error err = result;
    ShowErrorFmt("bots: crafter kit for {} failed: {}", name, err.what());
    return false;
}

void giveKit(Bot& bot, sol::state& lua, CCharEntity* PChar, const uint8 craft, const timer::time_point tick)
{
    if (gReady.contains(bot.charId))
    {
        return;
    }
    if (const auto wait = gKitNext.find(bot.charId); wait != gKitNext.end() && tick < wait->second)
    {
        return;
    }
    if (charutils::GetCharVar(PChar, "crafter-ready") != 0)
    {
        gReady.insert(bot.charId);
        return;
    }
    // A kit crystal granted after the paid baseline was snapshotted looks like the player's material.
    if (const auto board = gBoard.find(bot.charId);
        board != gBoard.end() && board->second.active && board->second.active->paid && !board->second.active->baseline.empty())
    {
        return;
    }

    const auto tenths = skillTenths();
    const auto rank   = skillRankFor(tenths);
    const auto skill  = static_cast<uint8>(49 + craft);
    const auto cap    = levelCap();
    const auto bit    = 1u << (craft + 1);

    const bool raiseLevel = PChar->GetMLevel() < cap;
    const bool raiseSkill = PChar->RealSkills.skill[skill] < tenths || PChar->RealSkills.rank[skill] < rank;
    std::vector<uint16> gearGrant;
    uint16              crystalId  = 0;
    uint32              crystalQty = 0;
    std::string script = fmt::format("local p = GetPlayerByID({})\n"
                                     "if p == nil then return end\n",
                                     PChar->id);
    if (raiseLevel)
    {
        script += fmt::format("p:setLevel({})\n", static_cast<unsigned>(cap));
    }
    if (raiseSkill)
    {
        script += fmt::format("p:setSkillRank({}, {})\np:setSkillLevel({}, {})\n", static_cast<unsigned>(skill), static_cast<unsigned>(rank),
                              static_cast<unsigned>(skill), static_cast<unsigned>(tenths));
    }
    // Grok merge fix round (Claude #8): the key item line is logged only when it was really missing.
    const bool needWay = !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(kKeyItem[craft]));
    if (needWay)
    {
        script += fmt::format("p:addKeyItem({})\n", kKeyItem[craft]);
    }
    const auto member = static_cast<uint32>(charutils::GetCharVar(PChar, "Guild_Member"));
    if ((member & bit) == 0)
    {
        script += fmt::format("p:setCharVar('Guild_Member', {})\n", member | bit);
    }

    for (const char* name : kGear[craft])
    {
        const auto id = idOf(name);
        if (id == 0 || charutils::HasItem(PChar, id))
        {
            continue;
        }
        script += fmt::format("p:addItem({{ id = {}, quantity = 1, silent = true }})\np:equipItem({})\n", id, id);
        gearGrant.push_back(id);
    }
    if (const auto crystal = idOf(kCrystal[craft]); crystal != 0)
    {
        const auto reserved = crafterOwedQty(PChar, crystal);
        const auto held     = heldCount(PChar, crystal);
        const auto own      = held > reserved ? held - reserved : 0;
        if (own < 12)
        {
            crystalId  = crystal;
            crystalQty = 12 - own;
            script += fmt::format("p:addItem({{ id = {}, quantity = {}, silent = true }})\n", crystalId, crystalQty);
        }
    }

    gKitNext[bot.charId] = tick + std::chrono::seconds(30);
    if (!scriptOk(lua, script, bot.name))
    {
        return;
    }
    if (raiseLevel)
    {
        logGrant(bot, fmt::format("level {}", static_cast<unsigned>(cap)));
    }
    if (raiseSkill)
    {
        logGrant(bot, fmt::format("{} {:.1f}", crafter::kCraftName[craft], tenths / 10.0));
    }
    if (needWay)
    {
        logGrant(bot, kWay[craft]);
    }
    if ((member & bit) == 0)
    {
        logGrant(bot, fmt::format("{} guild", crafter::kCraftName[craft]));
    }
    for (const auto id : gearGrant)
    {
        logGrant(bot, itemLabel(id));
    }
    if (crystalId != 0)
    {
        logGrant(bot, fmt::format("{} x{}", itemLabel(crystalId), crystalQty));
    }
    if (PChar->RealSkills.skill[skill] < tenths)
    {
        return;
    }
    charutils::SetCharVar(PChar, "crafter-ready", 1);
    gReady.insert(bot.charId);
    ShowInfoFmt("bots: crafter {} ready ({} {:.1f})", bot.name, crafter::kCraftName[craft], PChar->RealSkills.skill[skill] / 10.0);
}

auto matsCovered(CCharEntity* PChar, const Request& job) -> bool
{
    std::unordered_map<uint16, uint32> need;
    if (job.crystal != 0)
    {
        ++need[job.crystal];
    }
    for (const auto id : job.ingredient)
    {
        if (id != 0)
        {
            ++need[id];
        }
    }
    for (const auto& [id, count] : need)
    {
        const auto reserved = crafterOwedQty(PChar, id);
        const auto held     = heldCount(PChar, id);
        const auto own      = held > reserved ? held - reserved : 0;
        if (own < count)
        {
            return false;
        }
    }
    return true;
}

void grantMats(Bot& bot, sol::state& lua, CCharEntity* PChar, Request& job, const timer::time_point tick)
{
    if (job.matsDone || tick < job.matsNext)
    {
        return;
    }
    // A paid request never grants materials. A recipe key item is not a trade stack, and the synth
    // refuses without it, so that one grant still happens before any materials are taken.
    if (job.paid)
    {
        if (job.keyItem == 0 || charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(job.keyItem)))
        {
            job.matsDone = true;
            return;
        }
        const auto script = fmt::format("local p = GetPlayerByID({})\nif p == nil then return end\np:addKeyItem({})\n", PChar->id, job.keyItem);
        if (!scriptOk(lua, script, bot.name) || !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(job.keyItem)))
        {
            job.matsNext = tick + std::chrono::seconds(30);
            return;
        }
        logGrant(bot, fmt::format("key item {} for {}", job.keyItem, job.item));
        job.matsDone = true;
        return;
    }
    if (!crafterFree())
    {
        return;
    }
    std::unordered_map<uint16, uint32> need;
    if (job.crystal != 0)
    {
        ++need[job.crystal];
    }
    for (const auto id : job.ingredient)
    {
        if (id != 0)
        {
            ++need[id];
        }
    }
    std::string script = fmt::format("local p = GetPlayerByID({})\nif p == nil then return end\n", PChar->id);
    std::vector<std::string> granted;
    bool                     any = false;
    for (const auto& [id, count] : need)
    {
        const auto reserved = crafterOwedQty(PChar, id);
        const auto held     = heldCount(PChar, id);
        const auto own      = held > reserved ? held - reserved : 0;
        if (own >= count)
        {
            continue;
        }
        const auto qty = count - own;
        script += fmt::format("p:addItem({{ id = {}, quantity = {}, silent = true }})\n", id, qty);
        granted.push_back(fmt::format("{} x{} for {}", itemLabel(id), qty, job.item));
        any = true;
    }
    // Grok merge fix round (Claude #8, agy #9b): the key item is granted and logged only when it was really missing.
    const bool needKey = job.keyItem != 0 && !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(job.keyItem));
    if (needKey)
    {
        script += fmt::format("p:addKeyItem({})\n", job.keyItem);
        granted.push_back(fmt::format("key item {} for {}", job.keyItem, job.item));
    }
    // Grok merge fix round (Claude #4, agy #9a): p:addItem on a full bag adds nothing and throws nothing. Each new
    // stack needs a slot, and the result one more: short of that, nothing is granted and the stall is logged once.
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    const int  slotsNeed = static_cast<int>(granted.size()) - (needKey ? 1 : 0) + 1;
    const int  slotsFree = bag != nullptr ? static_cast<int>(bag->GetFreeSlotsCount()) : 0;
    if (any && slotsFree < slotsNeed)
    {
        if (gBagSaid.insert(bot.charId).second)
        {
            ShowInfoFmt("bots: crafter {} bag full ({} free, {} needed for {})", bot.name, slotsFree, slotsNeed, job.item);
        }
        job.bagFull = true;
        return;
    }
    gBagSaid.erase(bot.charId);
    if ((any || needKey) && !scriptOk(lua, script, bot.name))
    {
        job.matsNext = tick + std::chrono::seconds(30);
        return;
    }
    if (!matsCovered(PChar, job))
    {
        if (!job.matsSaid)
        {
            ShowInfoFmt("bots: crafter {} stalls on {} for {} (materials did not land)", bot.name, job.item, job.player);
            job.matsSaid = true;
        }
        job.matsNext = tick + std::chrono::seconds(30);
        return;
    }
    for (const auto& what : granted)
    {
        logGrant(bot, what);
    }
    job.matsDone = true;
}

void standAtSpot(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    const auto craft = gCraftOf.find(bot.charId);
    if (craft == gCraftOf.end())
    {
        return;
    }
    const auto pos = spotPos(craft->second);
    if (PChar->getZone() != xi::ZoneId::LowerJeuno)
    {
        if (!routeActive(bot.charId))
        {
            travel(PChar, xi::ZoneId::LowerJeuno, pos, "crafter");
        }
        return;
    }
    if (routeActive(bot.charId))
    {
        endRoute(bot.charId);
    }
    if (distance(PChar->loc.p, pos) > kArrive)
    {
        walkTo(PChar, pos, kArrive, tick, "crafter", &bot, &packets);
        return;
    }
    bots::stand(PChar);
}

auto requestFrom(const CraftMake& make, CCharEntity* player, const bool coming) -> Request
{
    Request job;
    job.playerId = player->id;
    job.player   = player->getName();
    job.item     = make.name;
    job.recipeId = make.id;
    job.result   = make.result;
    job.crystal  = make.crystal;
    for (int i = 0; i < 8; ++i)
    {
        job.ingredient[i] = make.ingredient[i];
    }
    job.keyItem  = make.keyItem;
    job.coming   = coming;
    job.deadline = timer::now() + kGiveUp;
    return job;
}

auto joinAnd(const std::vector<std::string>& parts) -> std::string
{
    if (parts.empty())
    {
        return {};
    }
    if (parts.size() == 1)
    {
        return parts[0];
    }
    if (parts.size() == 2)
    {
        return parts[0] + " and " + parts[1];
    }
    std::string out = parts[0];
    for (std::size_t i = 1; i < parts.size(); ++i)
    {
        out += (i + 1 == parts.size()) ? ", and " : ", ";
        out += parts[i];
    }
    return out;
}

auto pieceWords(const uint16 id, const uint32 qty) -> std::string
{
    if (id == static_cast<uint16>(ITEMID::GIL))
    {
        return fmt::format("{} gil", qty);
    }
    const auto name = itemLabel(id);
    if (qty <= 1)
    {
        return fmt::format("{} {}", crafter::craftArticle(name), name);
    }
    return fmt::format("{} x{}", name, qty);
}

auto recipePieces(const Request& job) -> std::vector<crafter::TradePiece>
{
    std::vector<crafter::TradePiece> out;
    const auto                       add = [&](const uint16 id, const uint32 qty)
    {
        if (id == 0 || qty == 0)
        {
            return;
        }
        for (auto& row : out)
        {
            if (row.id == id)
            {
                row.qty += qty;
                return;
            }
        }
        out.push_back(crafter::TradePiece{ id, qty });
    };
    for (const auto id : job.ingredient)
    {
        add(id, 1);
    }
    add(job.crystal, 1);
    return out;
}

auto matPhrase(const Request& job) -> std::string
{
    std::vector<std::string> parts;
    for (const auto& row : recipePieces(job))
    {
        parts.push_back(pieceWords(row.id, row.qty));
    }
    return joinAnd(parts);
}

auto gapPhrase(const std::vector<crafter::TradePiece>& rows) -> std::string
{
    std::vector<std::string> parts;
    for (const auto& row : rows)
    {
        parts.push_back(pieceWords(row.id, row.qty));
    }
    return joinAnd(parts);
}

void clearOffer(Request& job)
{
    job.offer.fill({});
    job.playerMade = false;
}

auto offeredPieces(const Request& job) -> std::vector<crafter::TradePiece>
{
    std::vector<crafter::TradePiece> out;
    for (const auto& row : job.offer)
    {
        if (row.id != 0 && row.qty != 0)
        {
            out.push_back(row);
        }
    }
    return out;
}

auto heldOf(const uint16 id, const std::vector<crafter::TradePiece>& rows) -> uint32
{
    for (const auto& row : rows)
    {
        if (row.id == id)
        {
            return row.qty;
        }
    }
    return 0;
}

auto snapshotMats(CCharEntity* PChar, const Request& job) -> std::vector<crafter::TradePiece>
{
    std::vector<crafter::TradePiece> out;
    for (const auto& row : recipePieces(job))
    {
        out.push_back(crafter::TradePiece{ row.id, heldCount(PChar, row.id) });
    }
    return out;
}

// What the player handed over that the synth did not take. The kit's own stack is the baseline.
auto survivors(CCharEntity* PChar, const Request& job) -> std::vector<crafter::TradePiece>
{
    std::vector<crafter::TradePiece> out;
    // No baseline means nothing has been taken. The kit crystal must not count as the player's.
    if (job.baseline.empty())
    {
        return out;
    }
    for (const auto& row : recipePieces(job))
    {
        const auto have = heldCount(PChar, row.id);
        const auto base = heldOf(row.id, job.baseline);
        if (have > base)
        {
            out.push_back(crafter::TradePiece{ row.id, have - base });
        }
    }
    return out;
}

void ensureOwed(CCharEntity* PChar, const uint32 charId)
{
    if (PChar == nullptr || charId == 0 || !gOweLoaded.insert(charId).second)
    {
        return;
    }
    const int n = PChar->getCharVar("crafter-owe-n");
    if (n <= 0)
    {
        return;
    }
    auto& book = gOwed[charId];
    for (int i = 0; i < n && i < kOweMax; ++i)
    {
        const auto player = PChar->getCharVar(fmt::format("crafter-owe-p{}", i));
        const auto item   = PChar->getCharVar(fmt::format("crafter-owe-i{}", i));
        const auto qty    = PChar->getCharVar(fmt::format("crafter-owe-q{}", i));
        if (player <= 0 || item <= 0 || qty <= 0)
        {
            continue;
        }
        crafter::oweAdd(book, static_cast<uint32>(player), static_cast<uint16>(item), static_cast<uint32>(qty));
    }
}

void saveOwed(CCharEntity* PChar, const uint32 charId)
{
    if (PChar == nullptr)
    {
        return;
    }
    const auto& book = gOwed[charId];
    const int   n    = static_cast<int>(std::min(book.size(), static_cast<std::size_t>(kOweMax)));
    for (int i = 0; i < n; ++i)
    {
        const auto& row = book[static_cast<std::size_t>(i)];
        charutils::SetCharVar(PChar, fmt::format("crafter-owe-p{}", i), static_cast<int32>(row.player));
        charutils::SetCharVar(PChar, fmt::format("crafter-owe-i{}", i), static_cast<int32>(row.item));
        charutils::SetCharVar(PChar, fmt::format("crafter-owe-q{}", i), static_cast<int32>(row.qty));
    }
    charutils::SetCharVar(PChar, "crafter-owe-n", n);
    if (book.size() > static_cast<std::size_t>(kOweMax))
    {
        ShowErrorFmt("bots: crafter char {} owes {} stacks, only {} are saved", charId, book.size(), kOweMax);
    }
}

auto owesPlayer(const uint32 charId, const uint32 playerId) -> bool
{
    if (playerId == 0)
    {
        return false;
    }
    const auto it = gOwed.find(charId);
    if (it == gOwed.end())
    {
        return false;
    }
    return !crafter::owedFor(it->second, playerId).empty();
}

// What this paid job is still holding for its player. The kit's baseline is not theirs.
// A result that is also a recipe ingredient is already in the survivor count.
auto holdingsOf(CCharEntity* PChar, const Request& job) -> std::vector<crafter::TradePiece>
{
    auto out = survivors(PChar, job);
    if (job.madeId == 0 || PChar == nullptr)
    {
        return out;
    }
    for (const auto& row : recipePieces(job))
    {
        if (row.id == job.madeId)
        {
            return out;
        }
    }
    const auto have   = heldCount(PChar, job.madeId);
    const bool handed = job.madeHave > 0 && have < job.madeHave;
    if (handed)
    {
        return out;
    }
    const auto qty = std::min(have, std::max<uint32>(job.madeQty, 1));
    if (qty > 0)
    {
        out.push_back(crafter::TradePiece{ job.madeId, qty });
    }
    return out;
}

// Replace this player's booked rows with what the job is holding now. Empty clears the debt.
// Logging is for a hand-back that cannot happen now, not for the ordinary take.
auto rememberOwed(CCharEntity* PChar, const uint32 charId, const Request& job, const bool logIt, const Bot* bot) -> bool
{
    if (!job.paid || PChar == nullptr || charId == 0)
    {
        return false;
    }
    if (job.baseline.empty() && job.madeId == 0)
    {
        return false;
    }
    ensureOwed(PChar, charId);
    const auto held = holdingsOf(PChar, job);
    auto&      book = gOwed[charId];
    std::erase_if(book, [&](const crafter::OwedRow& row) { return row.player == job.playerId; });
    for (const auto& row : held)
    {
        crafter::oweAdd(book, job.playerId, row.id, row.qty);
    }
    if (!job.player.empty())
    {
        gOweName[job.playerId] = job.player;
    }
    saveOwed(PChar, charId);
    if (held.empty())
    {
        gOweTold[charId].erase(job.playerId);
        return false;
    }
    if (logIt && bot != nullptr)
    {
        ShowInfoFmt("bots: crafter {} owes {} to {} ({})", bot->name, gapPhrase(held), job.player, job.item);
    }
    return true;
}

void pruneQueue(Bot& bot, Board& board)
{
    std::erase_if(board.waiting, [&](const Request& job)
                  {
                      if (zoneutils::GetChar(job.playerId) != nullptr)
                      {
                          return false;
                      }
                      ShowInfoFmt("bots: crafter {} dropped offline {} from the queue", bot.name, job.player);
                      return true;
                  });
}

// The player opened the window themselves. Accept it so our own ask is not stuck behind it.
void sendTradeKind(Bot& bot, PacketSystem& packets, GP_CLI_COMMAND_TRADE_RES_KIND kind);

auto takePlayerTrade(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 playerId, const bool tradeOpen) -> bool
{
    if (tradeOpen || PChar == nullptr || playerId == 0)
    {
        return false;
    }
    const bool pending    = PChar->TradePending.entity.ActIndex != 0;
    const bool fromPlayer = PChar->TradePending.entity.UniqueNo == playerId;
    if (pending && fromPlayer && !PChar->TradePending.initiator)
    {
        sendTradeKind(bot, packets, GP_CLI_COMMAND_TRADE_RES_KIND::Start);
        return true;
    }
    return false;
}

auto returnHoldTell(const Request& job, const bool missed) -> std::string
{
    const auto art = crafter::craftArticle(job.item);
    if (job.returnWhy == "break")
    {
        return missed ? fmt::format("The synth for {} {} broke, and I couldn't reach you. I'll hold what is left and trade it when I see you.", art, job.item)
                      : fmt::format("The synth for {} {} broke. I'll hold what is left and trade it when I see you.", art, job.item);
    }
    if (job.returnWhy == "inventory full")
    {
        return fmt::format("My bag was full, so I couldn't finish {} {}. I'll hold what I still have and trade it when I see you.", art, job.item);
    }
    if (job.returnWhy == "no materials")
    {
        return fmt::format("I didn't get the rest of the materials for {} {}. I'll hold what I took and trade it when I see you.", art, job.item);
    }
    if (job.returnWhy == "could not synth")
    {
        return fmt::format("I couldn't start the synth for {} {}. I'll hold your materials and trade them when I see you.", art, job.item);
    }
    return fmt::format("I'll hold what I still have of {} {} and trade it when I see you.", art, job.item);
}

auto watchedQty(CCharEntity* PChar, const Request& job) -> uint32
{
    uint32 sum = 0;
    for (const auto& row : recipePieces(job))
    {
        sum += heldCount(PChar, row.id);
    }
    return sum;
}

void sendTradeKind(Bot& bot, PacketSystem& packets, const GP_CLI_COMMAND_TRADE_RES_KIND kind)
{
    auto packet = makePacket<GP_CLI_COMMAND_TRADE_RES>();
    packet->as<GP_CLI_COMMAND_TRADE_RES>()->Kind = static_cast<uint32_t>(kind);
    send(bot, packets, *packet);
}

// Several items, trade slots 1-8 (0 is gil). A ninth stack waits for the next window.
// False when nothing was placed: the caller must not send the player an empty Make.
auto sendTradeRows(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const std::vector<crafter::TradePiece>& pieces) -> bool
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr)
    {
        return false;
    }
    std::vector<uint32> used(static_cast<std::size_t>(bag->GetSize()) + 1, 0);
    uint8               index = 1;
    for (const auto& piece : pieces)
    {
        if (index > 8)
        {
            break;
        }
        if (piece.id == 0 || piece.qty == 0)
        {
            continue;
        }
        std::vector<uint8>  slots;
        std::vector<uint32> stacks;
        for (uint8 slot = 1; slot <= bag->GetSize(); ++slot)
        {
            const auto* item = bag->GetItem(slot);
            if (item == nullptr || item->getID() != piece.id || item->isBusy() || item->getQuantity() == 0)
            {
                continue;
            }
            const auto already = slot < used.size() ? used[slot] : 0;
            if (item->getQuantity() <= already)
            {
                continue;
            }
            slots.push_back(slot);
            stacks.push_back(item->getQuantity() - already);
        }
        auto split = crafter::splitTrade(piece.qty, stacks);
        const auto room = static_cast<std::size_t>(9 - index);
        if (split.size() > room)
        {
            split.resize(room);
        }
        for (std::size_t i = 0; i < split.size() && index <= 8; ++i)
        {
            if (split[i] == 0)
            {
                continue;
            }
            auto  list = makePacket<GP_CLI_COMMAND_TRADE_LIST>();
            auto* row  = list->as<GP_CLI_COMMAND_TRADE_LIST>();
            row->ItemNum    = split[i];
            row->ItemNo     = piece.id;
            row->ItemIndex  = slots[i];
            row->TradeIndex = index++;
            if (slots[i] < used.size())
            {
                used[slots[i]] += split[i];
            }
            send(bot, packets, *list);
        }
    }

    if (index == 1)
    {
        return false;
    }

    auto  res  = makePacket<GP_CLI_COMMAND_TRADE_RES>();
    auto* kind = res->as<GP_CLI_COMMAND_TRADE_RES>();
    kind->Kind = static_cast<uint32_t>(GP_CLI_COMMAND_TRADE_RES_KIND::Make);
    // 0x033 does not read TradeCounter, and the server's own 0x023 leaves it 0. Sending 0 matches this LSB.
    kind->TradeCounter = 0;
    send(bot, packets, *res);
    return true;
}

// A tell is copied into a 128-byte field and cut with no mark. A material list is sent in pieces.
void tellFit(const Bot& bot, const std::string& to, std::string text)
{
    constexpr std::size_t cap = 120;
    for (int part = 0; part < 4 && !text.empty(); ++part)
    {
        if (text.size() <= cap)
        {
            tell(bot, to, text);
            return;
        }
        auto cut = text.rfind(' ', cap);
        if (cut == std::string::npos || cut < 40)
        {
            cut = cap;
        }
        tell(bot, to, text.substr(0, cut));
        if (cut < text.size() && text[cut] == ' ')
        {
            ++cut;
        }
        text.erase(0, cut);
    }
}

void tellAccept(const Bot& bot, const Request& job)
{
    const auto art = crafter::craftArticle(job.item);
    if (job.paid)
    {
        const auto mats = matPhrase(job);
        ShowInfoFmt("bots: crafter {} asked {} for {} ({})", bot.name, job.player, mats, job.item);
        if (job.coming)
        {
            tellFit(bot, job.player, fmt::format("I can make {} {} for you. I'm coming to you. Trade me {}.", art, job.item, mats));
        }
        else
        {
            tellFit(bot, job.player, fmt::format("I can make {} {} for you. Meet me at {}, and trade me {}.", art, job.item, kMeet, mats));
        }
        return;
    }
    if (job.coming)
    {
        tell(bot, job.player, fmt::format("I can make {} {} for you. I'm coming to you.", art, job.item));
    }
    else
    {
        tell(bot, job.player, fmt::format("I can make {} {} for you. Meet me at {}.", art, job.item, kMeet));
    }
}

void tellGiveUp(const Bot& bot, const Request& job, const bool made)
{
    const auto art = crafter::craftArticle(job.item);
    if (made)
    {
        tell(bot, job.player, fmt::format("I made {} {} but I couldn't reach you to trade it.", art, job.item));
    }
    else
    {
        tell(bot, job.player, fmt::format("I couldn't reach you, so I won't make {} {}.", art, job.item));
    }
    ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
}

// Grok merge fix round (Claude #4, agy #9): a request that ends leaves nothing behind. Copies of the result (a trade
// that did not go through, extra HQ copies) and unused materials are dropped, so the bag does not fill for good.
// The kit crystal stays. An equipped or traded piece is busy and stays.
void dropLeftovers(Bot& bot, CCharEntity* PChar, const Request& job)
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr || PChar->loc.zone == nullptr || PChar->isInEvent())
    {
        return;
    }
    // A paid result and the player's materials are booked, then offered later. They are never dropped.
    if (job.paid)
    {
        return;
    }
    uint16 kitCrystal = 0;
    if (const auto craft = gCraftOf.find(bot.charId); craft != gCraftOf.end())
    {
        kitCrystal = idOf(kCrystal[craft->second]);
    }
    std::vector<uint16> ids;
    const auto          add = [&](const uint16 id)
    {
        if (id != 0 && id != kitCrystal && std::ranges::find(ids, id) == ids.end())
        {
            ids.push_back(id);
        }
    };
    add(job.madeId);
    add(job.result);
    add(job.crystal);
    for (const auto id : job.ingredient)
    {
        add(id);
    }
    ensureOwed(PChar, bot.charId);
    std::unordered_map<uint16, uint32> protect;
    for (const auto id : ids)
    {
        protect[id] = crafter::owedItemQty(gOwed[bot.charId], id);
    }
    uint32 dropped = 0;
    for (uint8 slot = 1; slot <= bag->GetSize(); ++slot)
    {
        const auto* row = bag->GetItem(slot);
        if (row == nullptr || row->isBusy() || row->getQuantity() == 0 || std::ranges::find(ids, row->getID()) == ids.end())
        {
            continue;
        }
        auto&      keep = protect[row->getID()];
        const auto qty  = row->getQuantity();
        if (keep >= qty)
        {
            keep -= qty;
            continue;
        }
        const auto dropQty = qty - keep;
        keep                = 0;
        charutils::DropItem(PChar, xi::Container::Inventory, slot, static_cast<int32>(dropQty), row->getID());
        ++dropped;
    }
    if (dropped > 0)
    {
        ShowInfoFmt("bots: crafter {} dropped {} leftover stacks from {}", bot.name, dropped, job.item);
    }
}

void promote(Bot& bot, Board& board)
{
    if (board.active)
    {
        if (board.active->paid)
        {
            if (auto* who = bot.entity(); who != nullptr)
            {
                rememberOwed(who, bot.charId, *board.active, true, &bot);
            }
        }
        dropLeftovers(bot, bot.entity(), *board.active);
    }
    board.active.reset();
    pruneQueue(bot, board);
    if (board.waiting.empty())
    {
        return;
    }
    board.active = std::move(board.waiting.front());
    board.waiting.erase(board.waiting.begin());
    auto& job    = *board.active;
    job.phase    = kPhaseMats;
    job.matsDone = false;
    job.deadline = timer::now() + kGiveUp;
    job.coming   = false;
    if (auto* PChar = bot.entity(); PChar != nullptr)
    {
        job.coming = sameZone(PChar, job.playerId) != nullptr;
    }
    ShowInfoFmt("bots: crafter {} accepted {} for {}", bot.name, job.item, job.player);
    tellAccept(bot, job);
}

void sendTradeAsk(Bot& bot, PacketSystem& packets, CCharEntity* player)
{
    auto  packet = makePacket<GP_CLI_COMMAND_TRADE_REQ>();
    auto* ask    = packet->as<GP_CLI_COMMAND_TRADE_REQ>();
    ask->UniqueNo = player->id;
    ask->ActIndex = player->targid;
    ask->padding00 = 0;
    send(bot, packets, *packet);
}

// Grok merge fix round (agy #4): one trade row per bag stack (up to eight), each no more than that stack holds.
// A multi-stack HQ result, or a partial stack already in the bag, was one row asking for more than its slot had.
auto sendTradeItem(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint16 itemId, const uint32 qty) -> bool
{
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr)
    {
        return false;
    }
    std::vector<uint8>  slots;
    std::vector<uint32> stacks;
    for (uint8 slot = 1; slot <= bag->GetSize(); ++slot)
    {
        const auto* item = bag->GetItem(slot);
        if (item != nullptr && item->getID() == itemId && !item->isBusy() && item->getQuantity() > 0)
        {
            slots.push_back(slot);
            stacks.push_back(item->getQuantity());
        }
    }
    const auto  split = crafter::splitTrade(qty, stacks);
    // Slot 0 is gil. An item there is rejected, so the result starts at 1.
    uint8       index = 1;
    for (std::size_t i = 0; i < split.size() && index <= 8; ++i)
    {
        if (split[i] == 0)
        {
            continue;
        }
        auto  list = makePacket<GP_CLI_COMMAND_TRADE_LIST>();
        auto* row  = list->as<GP_CLI_COMMAND_TRADE_LIST>();
        row->ItemNum    = split[i];
        row->ItemNo     = itemId;
        row->ItemIndex  = slots[i];
        row->TradeIndex = index++;
        send(bot, packets, *list);
    }

    if (index == 1)
    {
        return false;
    }

    auto  res  = makePacket<GP_CLI_COMMAND_TRADE_RES>();
    auto* kind = res->as<GP_CLI_COMMAND_TRADE_RES>();
    kind->Kind = static_cast<uint32_t>(GP_CLI_COMMAND_TRADE_RES_KIND::Make);
    // 0x033 does not read TradeCounter, and the server's own 0x023 leaves it 0. Sending 0 matches this LSB.
    kind->TradeCounter = 0;
    send(bot, packets, *res);
    return true;
}

auto tierWord(const SynthesisOutcome outcome) -> const char*
{
    switch (outcome)
    {
        case SynthesisOutcome::NQ: return "NQ";
        case SynthesisOutcome::HQ1: return "HQ1";
        case SynthesisOutcome::HQ2: return "HQ2";
        case SynthesisOutcome::HQ3: return "HQ3";
        default: return "break";
    }
}

auto tradeWhy(const crafter::TradeCheck& check) -> std::string
{
    std::string why;
    if (!check.missing.empty())
    {
        why += "missing " + gapPhrase(check.missing);
    }
    if (!check.extra.empty())
    {
        if (!why.empty())
        {
            why += ", ";
        }
        why += "extra " + gapPhrase(check.extra);
    }
    if (why.empty())
    {
        why = "did not match";
    }
    return why;
}

// What this trade still has to deliver. Before the first take, that is the whole recipe, kit crystals included.
auto stillOwed(CCharEntity* PChar, const Request& job) -> std::vector<crafter::TradePiece>
{
    const auto recipe = recipePieces(job);
    if (job.baseline.empty())
    {
        return recipe;
    }
    std::vector<crafter::TradePiece> out;
    for (const auto& row : recipe)
    {
        const auto have = heldCount(PChar, row.id);
        const auto base = heldOf(row.id, job.baseline);
        const auto got  = have > base ? have - base : 0;
        if (got < row.qty)
        {
            out.push_back(crafter::TradePiece{ row.id, row.qty - got });
        }
    }
    return out;
}

auto offerStacks(const Request& job) -> int
{
    int stacks = 0;
    for (const auto& row : job.offer)
    {
        if (row.qty != 0 && row.id != 0 && row.id != static_cast<uint16>(ITEMID::GIL))
        {
            ++stacks;
        }
    }
    return stacks;
}

void beginReturn(Bot& bot, Request& job, const timer::time_point tick, const std::vector<crafter::TradePiece>& left, const std::string& why)
{
    ShowInfoFmt("bots: crafter {} returning {} of {} to {} ({})", bot.name, gapPhrase(left), job.item, job.player, why);
    job.returning   = true;
    job.returnWhy   = why;
    job.phase       = kPhaseHand;
    job.tradeMade   = false;
    job.tradeAsked  = false;
    job.tradeCancel = false;
    job.handSpoil   = false;
    job.madeId      = 0;
    if (job.deadline < tick + std::chrono::seconds(60))
    {
        job.deadline = tick + std::chrono::seconds(60);
    }
}

// True when a paid job still holds the player's materials and the hand-back has started.
auto returnPaid(Bot& bot, CCharEntity* PChar, Request& job, const timer::time_point tick, const std::string& line, const std::string& why) -> bool
{
    if (!job.paid)
    {
        return false;
    }
    const auto left = survivors(PChar, job);
    if (left.empty())
    {
        return false;
    }
    tell(bot, job.player, line);
    beginReturn(bot, job, tick, left, why);
    rememberOwed(PChar, bot.charId, job, false, &bot);
    return true;
}

void workPaidMats(Bot& bot, PacketSystem& packets, CCharEntity* PChar, Board& board, Request& job, CCharEntity* player, const bool inRange, const bool late, const timer::time_point tick)
{
    const bool tradeOpen = PChar->activePlayerTradeTransaction() != nullptr;
    if (tradeOpen)
    {
        const auto* partner = PChar->tradePartner();
        if (partner != nullptr && partner->id != job.playerId)
        {
            declineTrade(bot, packets, PChar);
            return;
        }
    }
    else
    {
        // The partner can already be clear when a cancel or a zone arrives late, or not at all.
        clearOffer(job);
    }

    const auto art      = crafter::craftArticle(job.item);
    const bool exactNow = tradeOpen && job.playerMade && inRange &&
                          crafter::offerPays(offeredPieces(job), stillOwed(PChar, job)) == crafter::PayAct::Exact;
    // A partial trade after the deadline is the timeout, not a take. An exact one still starts the synth.
    if (late && !exactNow)
    {
        if (tradeOpen)
        {
            declineTrade(bot, packets, PChar);
        }
        clearOffer(job);
        if (returnPaid(bot, PChar, job, tick,
                       fmt::format("I didn't get the rest of the materials for {} {}. I'll trade back what I already took.", art, job.item),
                       "no materials"))
        {
            return;
        }
        tell(bot, job.player, fmt::format("I didn't get the materials for {} {}, so I'll move on.", art, job.item));
        ShowInfoFmt("bots: crafter {} gave up on {} for {} (no materials)", bot.name, job.item, job.player);
        promote(bot, board);
        return;
    }

    if (tradeOpen && job.playerMade && inRange)
    {
        const auto owed = stillOwed(PChar, job);
        const auto pay  = crafter::offerPays(offeredPieces(job), owed);
        if (job.keyItem != 0 && !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(job.keyItem)))
        {
            ShowInfoFmt("bots: crafter {} declined the trade for {} from {} (missing key item)", bot.name, job.item, job.player);
            tell(bot, job.player, fmt::format("I can't make {} {} yet. I don't have the key for it.", art, job.item));
            declineTrade(bot, packets, PChar);
            clearOffer(job);
            return;
        }
        if (pay == crafter::PayAct::Bad)
        {
            const auto check = crafter::checkTrade(offeredPieces(job), owed);
            const auto why   = tradeWhy(check);
            ShowInfoFmt("bots: crafter {} declined the trade for {} from {} ({})", bot.name, job.item, job.player, why);
            std::string text = fmt::format("That isn't the recipe for {} {}.", art, job.item);
            if (!check.missing.empty())
            {
                text += fmt::format(" Missing: {}.", gapPhrase(check.missing));
            }
            if (!check.extra.empty())
            {
                text += fmt::format(" Extra: {}.", gapPhrase(check.extra));
            }
            tellFit(bot, job.player, text);
            declineTrade(bot, packets, PChar);
            clearOffer(job);
            return;
        }

        auto*     bag      = PChar->getStorage(xi::Container::Inventory);
        const int stacks   = offerStacks(job);
        const int free     = bag != nullptr ? static_cast<int>(bag->GetFreeSlotsCount()) : 0;
        const int needFree = stacks + (pay == crafter::PayAct::Exact ? 1 : 0);
        if (bag == nullptr || free < needFree)
        {
            ShowInfoFmt("bots: crafter {} declined the trade for {} from {} (bag full)", bot.name, job.item, job.player);
            declineTrade(bot, packets, PChar);
            clearOffer(job);
            if (returnPaid(bot, PChar, job, tick,
                           fmt::format("My bag is full, so I can't take the rest for {} {}. I'll trade back what I already hold.", art, job.item),
                           "inventory full"))
            {
                return;
            }
            tell(bot, job.player, fmt::format("My bag is full, so I can't take the materials for {} {}.", art, job.item));
            ShowInfoFmt("bots: crafter {} gave up on {} for {} (inventory full)", bot.name, job.item, job.player);
            promote(bot, board);
            return;
        }

        const bool first = job.baseline.empty();
        const auto base  = first ? snapshotMats(PChar, job) : job.baseline;
        const auto before = watchedQty(PChar, job);
        sendTradeKind(bot, packets, GP_CLI_COMMAND_TRADE_RES_KIND::Make);
        if (watchedQty(PChar, job) <= before)
        {
            ShowInfoFmt("bots: crafter {} declined the trade for {} from {} (did not land)", bot.name, job.item, job.player);
            tell(bot, job.player, fmt::format("The trade didn't go through. Trade me the materials again if you still want {} {}.", art, job.item));
            declineTrade(bot, packets, PChar);
            clearOffer(job);
            return;
        }
        if (first)
        {
            job.baseline = base;
        }
        clearOffer(job);
        rememberOwed(PChar, bot.charId, job, false, &bot);
        const auto left = stillOwed(PChar, job);
        if (left.empty())
        {
            job.phase    = kPhaseSynth;
            job.deadline = std::max(job.deadline, tick + std::chrono::seconds(60));
            ShowInfoFmt("bots: crafter {} took the materials for {} from {}", bot.name, job.item, job.player);
            return;
        }
        ShowInfoFmt("bots: crafter {} took part of the materials for {} from {} (still {})", bot.name, job.item, job.player, gapPhrase(left));
        tellFit(bot, job.player, fmt::format("Got that. I still need {}. Trade me that.", gapPhrase(left)));
        return;
    }

    if (!inRange || player == nullptr)
    {
        if (player != nullptr)
        {
            walkTo(PChar, player->loc.p, kArrive, tick, "crafter", &bot, &packets);
        }
        else
        {
            standAtSpot(bot, packets, PChar, tick);
        }
        return;
    }

    bots::stand(PChar);
    takePlayerTrade(bot, packets, PChar, job.playerId, tradeOpen);
}

void workReturn(Bot& bot, PacketSystem& packets, CCharEntity* PChar, Board& board, Request& job, CCharEntity* player, const bool inRange, const bool late, const timer::time_point tick)
{
    const bool tradeOpen = PChar->activePlayerTradeTransaction() != nullptr;
    const auto art       = crafter::craftArticle(job.item);
    if (tradeOpen)
    {
        const auto* partner = PChar->tradePartner();
        if (partner != nullptr && partner->id != job.playerId)
        {
            declineTrade(bot, packets, PChar);
            return;
        }
    }

    if (job.handSpoil && tradeOpen)
    {
        declineTrade(bot, packets, PChar);
        tell(bot, job.player, fmt::format("Don't put items or gil in this trade. I'll offer what is left of {} {} again.", art, job.item));
        ShowInfoFmt("bots: crafter {} cancelled the return of {} for {} (player added items)", bot.name, job.item, job.player);
        job.handSpoil   = false;
        job.tradeMade   = false;
        job.tradeAsked  = false;
        job.tradeCancel = false;
        return;
    }

    if (job.tradeMade)
    {
        if (tradeOpen)
        {
            if (!job.tradeCancel && tick >= job.tradeAt + kTradeConfirm)
            {
                declineTrade(bot, packets, PChar);
                if (!late)
                {
                    tell(bot, job.player, fmt::format("You didn't take what was left of {} {}. I'll offer it again.", art, job.item));
                    ShowInfoFmt("bots: crafter {} offering {} back to {} again (trade not confirmed)", bot.name, job.item, job.player);
                    job.tradeCancel = true;
                    return;
                }
                tell(bot, job.player, returnHoldTell(job, false));
                promote(bot, board);
                return;
            }
            // The window did not close after the cancel. Keep the debt until the deadline.
            if (job.tradeCancel && late && tick >= job.tradeAt + kTradeConfirm + std::chrono::seconds(30))
            {
                tell(bot, job.player, returnHoldTell(job, false));
                promote(bot, board);
            }
            return;
        }
        if (watchedQty(PChar, job) < job.returnHave)
        {
            const auto left = survivors(PChar, job);
            if (!left.empty())
            {
                ShowInfoFmt("bots: crafter {} handed back part of {} to {} (still {})", bot.name, job.item, job.player, gapPhrase(left));
                job.deadline    = std::max(job.deadline, tick + std::chrono::seconds(60));
                job.tradeMade   = false;
                job.tradeAsked  = false;
                job.tradeCancel = false;
                rememberOwed(PChar, bot.charId, job, false, &bot);
                return;
            }
            ShowInfoFmt("bots: crafter {} handed back what was left of {} to {}", bot.name, job.item, job.player);
            promote(bot, board);
            return;
        }
        // The window closed and the stacks are still here. Offer them again until the deadline.
        if (!late)
        {
            if (!job.tradeCancel)
            {
                tell(bot, job.player, fmt::format("The trade for what was left of {} {} didn't go through. I'll offer it again.", art, job.item));
            }
            job.tradeMade   = false;
            job.tradeAsked  = false;
            job.tradeCancel = false;
            return;
        }
        tell(bot, job.player, returnHoldTell(job, false));
        promote(bot, board);
        return;
    }

    if (!inRange || player == nullptr)
    {
        if (late)
        {
            if (tradeOpen)
            {
                declineTrade(bot, packets, PChar);
            }
            tell(bot, job.player, returnHoldTell(job, true));
            promote(bot, board);
            return;
        }
        if (player != nullptr)
        {
            walkTo(PChar, player->loc.p, kArrive, tick, "crafter", &bot, &packets);
        }
        else
        {
            standAtSpot(bot, packets, PChar, tick);
        }
        return;
    }

    bots::stand(PChar);
    if (tradeOpen)
    {
        const auto left = survivors(PChar, job);
        if (left.empty())
        {
            declineTrade(bot, packets, PChar);
            promote(bot, board);
            return;
        }
        job.returnHave = watchedQty(PChar, job);
        if (!sendTradeRows(bot, packets, PChar, left))
        {
            declineTrade(bot, packets, PChar);
            return;
        }
        job.tradeMade = true;
        job.tradeAt   = tick;
        job.handSpoil = false;
        return;
    }

    if (late)
    {
        tell(bot, job.player, returnHoldTell(job, false));
        promote(bot, board);
        return;
    }

    if (takePlayerTrade(bot, packets, PChar, job.playerId, tradeOpen))
    {
        return;
    }
    const bool pending = PChar->TradePending.entity.ActIndex != 0;
    if (!job.tradeAsked || (!pending && tick >= job.askedAt + std::chrono::seconds(15)))
    {
        sendTradeAsk(bot, packets, player);
        job.tradeAsked = true;
        job.askedAt    = tick;
    }
}

void workJob(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    auto it = gBoard.find(bot.charId);
    if (it == gBoard.end() || !it->second.active)
    {
        standAtSpot(bot, packets, PChar, tick);
        return;
    }
    auto& board = it->second;
    auto& job   = *board.active;
    auto* player = sameZone(PChar, job.playerId);
    const bool inRange = player != nullptr && distance(PChar->loc.p, player->loc.p) < kTradeRange;
    const bool late    = tick >= job.deadline;

    if (job.phase == kPhaseWait)
    {
        if (PChar->animation == xi::Animation::Synth)
        {
            job.sawSynth = true;
            bots::stand(PChar);
            return;
        }
        // The packet never started the animation. A leftover craftState from an earlier synth is not this result.
        if (!job.sawSynth)
        {
            job.phase = kPhaseSynth;
            return;
        }
        if (PChar->craftState().recipeId() != job.recipeId)
        {
            job.phase    = kPhaseSynth;
            job.sawSynth = false;
            return;
        }
        const auto outcome = PChar->craftState().result();
        const auto word    = tierWord(outcome);
        uint16     made    = 0;
        if (outcome == SynthesisOutcome::NQ || outcome == SynthesisOutcome::HQ1 || outcome == SynthesisOutcome::HQ2 || outcome == SynthesisOutcome::HQ3)
        {
            made = PChar->craftState().resultTier(outcome).itemId;
        }
        ShowInfoFmt("bots: crafter {} crafted {} ({}) for {}", bot.name, job.item, word, job.player);
        if (made == 0)
        {
            const auto art = crafter::craftArticle(job.item);
            if (job.paid)
            {
                const auto left = survivors(PChar, job);
                if (left.empty())
                {
                    tell(bot, job.player, fmt::format("The synth for {} {} broke, and the materials were lost. Ask again if you want another try.", art, job.item));
                    ShowInfoFmt("bots: crafter {} synth broke for {} (nothing left)", bot.name, job.item);
                    promote(bot, board);
                    return;
                }
                tell(bot, job.player, fmt::format("The synth for {} {} broke. I'll trade you what is left.", art, job.item));
                beginReturn(bot, job, tick, left, "break");
                rememberOwed(PChar, bot.charId, job, false, &bot);
                return;
            }
            tell(bot, job.player, fmt::format("The synth for {} {} broke. Ask again if you want another try.", art, job.item));
            promote(bot, board);
            return;
        }
        const auto slot = findSlot(PChar, made);
        if (slot < 0)
        {
            const auto art = crafter::craftArticle(job.item);
            if (job.paid)
            {
                tell(bot, job.player, fmt::format("I made {} {} but it isn't in my bag to trade. I'll trade back anything of yours I still hold.", art, job.item));
                promote(bot, board);
                return;
            }
            tell(bot, job.player, fmt::format("I made {} {} but it isn't in my bag to trade.", art, job.item));
            ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
            promote(bot, board);
            return;
        }
        job.madeId   = made;
        job.madeQty  = std::max<uint32>(1, PChar->craftState().resultTier(outcome).qty);
        job.madeSlot = static_cast<uint8>(slot);
        job.phase    = kPhaseHand;
        // The synth is allowed to run past the five minutes. Once the item exists, the player still gets a minute to take the trade.
        if (job.deadline < tick + std::chrono::seconds(60))
        {
            job.deadline = tick + std::chrono::seconds(60);
        }
        if (job.paid)
        {
            rememberOwed(PChar, bot.charId, job, false, &bot);
        }
        return;
    }

    if (job.phase == kPhaseMats)
    {
        if (job.paid)
        {
            workPaidMats(bot, packets, PChar, board, job, player, inRange, late, tick);
            return;
        }
        standAtSpot(bot, packets, PChar, tick);
        // Grok merge fix round (agy #9): no room for the materials ends the request now, not at the five minutes.
        if (job.bagFull)
        {
            tell(bot, job.player, fmt::format("My bag is full, so I can't make {} {}.", crafter::craftArticle(job.item), job.item));
            ShowInfoFmt("bots: crafter {} gave up on {} for {} (inventory full)", bot.name, job.item, job.player);
            promote(bot, board);
            return;
        }
        if (job.matsDone && matsCovered(PChar, job))
        {
            job.phase = kPhaseSynth;
        }
        else if (late)
        {
            tell(bot, job.player, fmt::format("I couldn't get the materials together for {} {}.", crafter::craftArticle(job.item), job.item));
            ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
            promote(bot, board);
        }
        return;
    }

    if (job.phase == kPhaseSynth)
    {
        bots::stand(PChar);
        if (bot.sitting || PChar->animation == xi::Animation::Sit || PChar->animation == xi::Animation::Healing)
        {
            setSitting(bot, packets, false);
            return;
        }
        if (PChar->animation != xi::Animation::None)
        {
            if (late)
            {
                const auto art = crafter::craftArticle(job.item);
                if (returnPaid(bot, PChar, job, tick,
                               fmt::format("I couldn't start the synth for {} {}. I'll trade your materials back.", art, job.item), "could not synth"))
                {
                    return;
                }
                tell(bot, job.player, fmt::format("I couldn't start the synth for {} {}.", art, job.item));
                ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
                promote(bot, board);
            }
            return;
        }
        if (tick < job.synthNext || PChar->m_LastSynthTime + std::chrono::seconds(15) > tick)
        {
            if (late)
            {
                const auto art = crafter::craftArticle(job.item);
                if (returnPaid(bot, PChar, job, tick,
                               fmt::format("I couldn't start the synth for {} {}. I'll trade your materials back.", art, job.item), "could not synth"))
                {
                    return;
                }
                tell(bot, job.player, fmt::format("I couldn't start the synth for {} {}.", art, job.item));
                ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
                promote(bot, board);
            }
            return;
        }
        if (PChar->UContainer != nullptr && PChar->UContainer->GetType() != UCONTAINER_EMPTY)
        {
            if (late)
            {
                const auto art = crafter::craftArticle(job.item);
                if (returnPaid(bot, PChar, job, tick,
                               fmt::format("I couldn't start the synth for {} {}. I'll trade your materials back.", art, job.item), "could not synth"))
                {
                    return;
                }
                tell(bot, job.player, fmt::format("I couldn't start the synth for {} {}.", art, job.item));
                ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
                promote(bot, board);
            }
            return;
        }
        auto* bag = PChar->getStorage(xi::Container::Inventory);
        if (bag == nullptr || bag->GetFreeSlotsCount() < 1)
        {
            const auto art = crafter::craftArticle(job.item);
            if (returnPaid(bot, PChar, job, tick,
                           fmt::format("My bag is full, so I can't make {} {}. I'll trade your materials back.", art, job.item), "inventory full"))
            {
                return;
            }
            tell(bot, job.player, fmt::format("My bag is full, so I can't make {} {}.", art, job.item));
            ShowInfoFmt("bots: crafter {} gave up on {} for {} (inventory full)", bot.name, job.item, job.player);
            promote(bot, board);
            return;
        }
        if (crafterBeginSynth(bot, packets, PChar, job.recipeId) && PChar->animation == xi::Animation::Synth)
        {
            job.sawSynth = true;
            job.phase    = kPhaseWait;
            return;
        }
        job.synthNext = tick + std::chrono::seconds(15);
        if (late)
        {
            const auto art = crafter::craftArticle(job.item);
            if (returnPaid(bot, PChar, job, tick,
                           fmt::format("I couldn't start the synth for {} {}. I'll trade your materials back.", art, job.item), "could not synth"))
            {
                return;
            }
            tell(bot, job.player, fmt::format("I couldn't start the synth for {} {}.", art, job.item));
            ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
            promote(bot, board);
        }
        return;
    }

    if (job.phase != kPhaseHand)
    {
        return;
    }

    if (job.returning)
    {
        workReturn(bot, packets, PChar, board, job, player, inRange, late, tick);
        return;
    }

    // Grok merge fix round (Claude #6, agy #10): the window must be with the player this is for. Anyone else's is cancelled.
    const bool tradeOpen = PChar->activePlayerTradeTransaction() != nullptr;
    if (tradeOpen)
    {
        const auto* partner = PChar->tradePartner();
        if (partner != nullptr && partner->id != job.playerId)
        {
            declineTrade(bot, packets, PChar);
            return;
        }
    }

    // Grok merge fix round (agy #3): a finished trade is read before the range check. A player who confirms and walks
    // off at once was told "couldn't reach you" five minutes later, and the queue waited that long.
    const auto art = crafter::craftArticle(job.item);
    if (job.handSpoil && tradeOpen)
    {
        declineTrade(bot, packets, PChar);
        tell(bot, job.player, fmt::format("Don't put items or gil in this trade. I'll offer {} {} again.", art, job.item));
        ShowInfoFmt("bots: crafter {} cancelled the hand-off of {} for {} (player added items)", bot.name, job.item, job.player);
        job.handSpoil   = false;
        job.tradeMade   = false;
        job.tradeAsked  = false;
        job.tradeCancel = false;
        return;
    }

    if (job.tradeMade)
    {
        if (tradeOpen)
        {
            // A window the player never confirms is cancelled after a minute. A paid result is offered
            // again until the deadline, then kept and traded later. The free path still ends here.
            if (!job.tradeCancel && tick >= job.tradeAt + kTradeConfirm)
            {
                declineTrade(bot, packets, PChar);
                if (job.paid && !late)
                {
                    tell(bot, job.player, fmt::format("You didn't confirm the trade for {} {}. I'll offer it again.", art, job.item));
                    ShowInfoFmt("bots: crafter {} offering {} to {} again (trade not confirmed)", bot.name, job.item, job.player);
                    job.tradeCancel = true;
                    return;
                }
                if (job.paid)
                {
                    tell(bot, job.player, fmt::format("You didn't confirm the trade for {} {}. I'll hold it and trade it when I see you.", art, job.item));
                    promote(bot, board);
                    return;
                }
                tell(bot, job.player, fmt::format("You didn't confirm the trade for {} {}, so I'll move on.", art, job.item));
                ShowInfoFmt("bots: crafter {} gave up on {} for {} (trade not confirmed)", bot.name, job.item, job.player);
                job.tradeCancel = true;
            }
            else if (job.tradeCancel && tick >= job.tradeAt + kTradeConfirm + std::chrono::seconds(30))
            {
                if (job.paid && !late)
                {
                    return;
                }
                if (job.paid)
                {
                    tell(bot, job.player, fmt::format("You didn't confirm the trade for {} {}. I'll hold it and trade it when I see you.", art, job.item));
                }
                promote(bot, board);
            }
            return;
        }
        // A stack that still holds older copies is a hand-off when the count dropped.
        if (heldCount(PChar, job.madeId) < job.madeHave)
        {
            ShowInfoFmt("bots: crafter {} handed {} to {}", bot.name, job.item, job.player);
            promote(bot, board);
            return;
        }
        if (job.paid && !late)
        {
            if (!job.tradeCancel)
            {
                tell(bot, job.player, fmt::format("The trade for {} {} didn't go through. I'll offer it again.", art, job.item));
            }
            job.tradeMade   = false;
            job.tradeAsked  = false;
            job.tradeCancel = false;
            return;
        }
        if (job.paid)
        {
            tell(bot, job.player, fmt::format("The trade for {} {} didn't go through. I'll hold it and trade it when I see you.", art, job.item));
            promote(bot, board);
            return;
        }
        if (!job.tradeCancel)
        {
            tell(bot, job.player, fmt::format("The trade for {} {} didn't go through. Ask again if you still want it.", art, job.item));
            ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
        }
        promote(bot, board);
        return;
    }

    if (!inRange || player == nullptr)
    {
        if (late)
        {
            if (tradeOpen)
            {
                declineTrade(bot, packets, PChar);
            }
            if (job.paid)
            {
                tell(bot, job.player, fmt::format("I made {} {} but I couldn't reach you. I'll hold it and trade it when I see you.", art, job.item));
                promote(bot, board);
                return;
            }
            tellGiveUp(bot, job, job.madeId != 0);
            promote(bot, board);
            return;
        }
        if (player != nullptr)
        {
            walkTo(PChar, player->loc.p, kArrive, tick, "crafter", &bot, &packets);
        }
        else
        {
            standAtSpot(bot, packets, PChar, tick);
        }
        return;
    }

    bots::stand(PChar);
    if (tradeOpen)
    {
        const auto have = heldCount(PChar, job.madeId);
        if (findSlot(PChar, job.madeId) < 0 || have == 0)
        {
            declineTrade(bot, packets, PChar);
            if (job.paid)
            {
                tell(bot, job.player, fmt::format("I made {} {} but it isn't in my bag to trade. I'll trade back anything of yours I still hold.", art, job.item));
                promote(bot, board);
                return;
            }
            ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
            tell(bot, job.player, fmt::format("I don't have {} {} in my bag any more.", art, job.item));
            promote(bot, board);
            return;
        }
        job.madeHave = have;
        if (!sendTradeItem(bot, packets, PChar, job.madeId, std::min(job.madeQty, have)))
        {
            declineTrade(bot, packets, PChar);
            return;
        }
        job.tradeMade = true;
        job.tradeAt   = tick;
        job.handSpoil = false;
        return;
    }

    if (late)
    {
        if (job.paid)
        {
            tell(bot, job.player, fmt::format("I made {} {} but you didn't take the trade. I'll hold it and trade it when I see you.", art, job.item));
            promote(bot, board);
            return;
        }
        tell(bot, job.player, fmt::format("I made {} {} but you didn't take the trade, so I'll move on.", art, job.item));
        ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
        promote(bot, board);
        return;
    }

    if (takePlayerTrade(bot, packets, PChar, job.playerId, tradeOpen))
    {
        return;
    }
    const bool pending = PChar->TradePending.entity.ActIndex != 0;
    if (!job.tradeAsked || (!pending && tick >= job.askedAt + std::chrono::seconds(15)))
    {
        sendTradeAsk(bot, packets, player);
        job.tradeAsked = true;
        job.askedAt    = tick;
    }
}

auto alreadyQueued(const Board& board, const uint32 playerId, const std::string& item) -> bool
{
    if (board.active && board.active->playerId == playerId && board.active->item == item)
    {
        return true;
    }
    return std::ranges::any_of(board.waiting, [&](const Request& job) { return job.playerId == playerId && job.item == item; });
}

auto takeShout(std::vector<Bot>& online, const std::string& from, const std::string& text) -> bool
{
    auto* player = zoneutils::GetCharByName(from);
    if (player == nullptr || isPoolChar(player->id))
    {
        return false;
    }
    const auto folded = crafter::foldCraft(text);
    const auto phrase = crafter::craftAskPhrase(folded);
    if (phrase.size() < 3)
    {
        return false;
    }
    const auto makes = craftMakesNamed(phrase);
    if (makes.empty())
    {
        // Grok merge fix round (Claude #3, agy #1): "anyone want to make a static?" is not a craft request. With no
        // recipe, only a shout that names a craft or uses a craft word gets the tell (and is taken out of heard).
        if (!crafter::craftIntent(folded))
        {
            return false;
        }
        const int named = crafter::namedCraft(folded);
        Bot* who       = nullptr;
        int  bestCraft = 99;
        for (auto& bot : online)
        {
            const auto craft = gCraftOf.find(bot.charId);
            if (!crafterBot(bot) || craft == gCraftOf.end() || bot.entity() == nullptr)
            {
                continue;
            }
            if (named >= 0)
            {
                if (craft->second == static_cast<uint8>(named))
                {
                    who = &bot;
                    break;
                }
                continue;
            }
            if (craft->second < bestCraft)
            {
                bestCraft = craft->second;
                who       = &bot;
            }
        }
        if (who == nullptr)
        {
            return false;
        }
        ShowInfoFmt("bots: crafter {} heard {} ask for {}", who->name, player->getName(), phrase);
        ShowInfoFmt("bots: crafter {} declined {} for {} (no recipe)", who->name, phrase, player->getName());
        tell(*who, player->getName(), fmt::format("I can't make {} {}. I don't have a recipe for it.", crafter::craftArticle(phrase), phrase));
        return true;
    }

    // The online crafter of a recipe's main craft, or null.
    const auto crafterFor = [&](const int craft) -> Bot*
    {
        for (auto& bot : online)
        {
            const auto have = gCraftOf.find(bot.charId);
            if (crafterBot(bot) && have != gCraftOf.end() && have->second == static_cast<uint8>(craft) && bot.entity() != nullptr && !kazhamRideBusy(bot.charId))
            {
                return &bot;
            }
        }
        return nullptr;
    };
    // Every skill column covered by that crafter.
    const auto skillShort = [](CCharEntity* PCraft, const CraftMake& make) -> bool
    {
        for (int i = 0; i < 8; ++i)
        {
            if (make.need[i] != 0 && make.need[i] > static_cast<int>(PCraft->RealSkills.skill[static_cast<uint8>(49 + i)] / 10))
            {
                return true;
            }
        }
        return false;
    };

    std::vector<std::array<uint8_t, 8>> needs;
    std::vector<bool>                   makeable;
    needs.reserve(makes.size());
    makeable.reserve(makes.size());
    for (const auto& make : makes)
    {
        std::array<uint8_t, 8> row{};
        for (int i = 0; i < 8; ++i)
        {
            row[static_cast<std::size_t>(i)] = make.need[i];
        }
        needs.push_back(row);
        const auto* by = crafterFor(make.main);
        makeable.push_back(by != nullptr && !skillShort(by->entity(), make));
    }
    // Grok merge fix round (agy #11): a recipe the crafter can make beats a lower one with a subcraft it does not have.
    const int picked = crafter::pickRecipe(folded, needs, makeable);
    if (picked < 0)
    {
        return false;
    }
    const auto& make = makes[static_cast<std::size_t>(picked)];
    Bot*        who  = crafterFor(make.main);
    if (who == nullptr)
    {
        return false;
    }
    auto* PChar = who->entity();
    ShowInfoFmt("bots: crafter {} heard {} ask for {}", who->name, player->getName(), make.name);

    if (skillShort(PChar, make))
    {
        ShowInfoFmt("bots: crafter {} declined {} for {} (above skill)", who->name, make.name, player->getName());
        tell(*who, player->getName(), fmt::format("I can't make {} {}. That's above my skill.", crafter::craftArticle(make.name), make.name));
        return true;
    }
    if (!crafterFree())
    {
        if (PChar != nullptr)
        {
            ensureOwed(PChar, who->charId);
        }
        if (owesPlayer(who->charId, player->id))
        {
            if (gOweTold[who->charId].insert(player->id).second)
            {
                tell(*who, player->getName(), "I still have items of yours. I'll trade them when you're next to me.");
            }
            ShowInfoFmt("bots: crafter {} declined {} for {} (still holding their items)", who->name, make.name, player->getName());
            return true;
        }
        if (!gReady.contains(who->charId) && (PChar == nullptr || charutils::GetCharVar(PChar, "crafter-ready") == 0))
        {
            ShowInfoFmt("bots: crafter {} declined {} for {} (kit not ready)", who->name, make.name, player->getName());
            tell(*who, player->getName(), "I'm not ready to take materials yet. Ask again in a moment.");
            return true;
        }
        if (PChar != nullptr && charutils::GetCharVar(PChar, "crafter-ready") != 0)
        {
            gReady.insert(who->charId);
        }
        Request* held     = nullptr;
        bool     sameItem = false;
        for (auto& [id, board] : gBoard)
        {
            for (auto& bot : online)
            {
                if (bot.charId == id)
                {
                    pruneQueue(bot, board);
                    break;
                }
            }
            const auto look = [&](Request& job)
            {
                if (job.playerId != player->id)
                {
                    return;
                }
                if (job.item == make.name)
                {
                    sameItem = true;
                }
                if (held == nullptr)
                {
                    held = &job;
                }
            };
            if (board.active)
            {
                look(*board.active);
            }
            for (auto& job : board.waiting)
            {
                look(job);
            }
        }
        if (sameItem)
        {
            return true;
        }
        if (held != nullptr)
        {
            if (!held->repeatTold)
            {
                ShowInfoFmt("bots: crafter {} declined {} for {} (already waiting)", who->name, make.name, player->getName());
                tell(*who, player->getName(), "You already have a craft request in. Ask again when that one is done.");
                held->repeatTold = true;
            }
            return true;
        }
        auto& board = gBoard[who->charId];
        pruneQueue(*who, board);
        const auto offer = crafter::offerQueue(board.active.has_value(), static_cast<int>(board.waiting.size()), crafter::kQueuePaid);
        if (offer.act == crafter::QueueAct::Full)
        {
            ShowInfoFmt("bots: crafter {} declined {} for {} (queue full)", who->name, make.name, player->getName());
            tell(*who, player->getName(), "I already have five people waiting. Try again in a bit.");
            return true;
        }
        const bool coming = sameZone(PChar, player->id) != nullptr;
        auto       job    = requestFrom(make, player, coming);
        job.paid          = true;
        const auto mats   = matPhrase(job);
        const auto art    = crafter::craftArticle(job.item);
        if (offer.act == crafter::QueueAct::Queue)
        {
            board.waiting.push_back(std::move(job));
            ShowInfoFmt("bots: crafter {} queued {} for {} ({})", who->name, make.name, player->getName(), offer.place);
            tellFit(*who, player->getName(), fmt::format("You're number {} for {} {}. I'll need {}.", offer.place, art, make.name, mats));
            return true;
        }
        board.active = std::move(job);
        ShowInfoFmt("bots: crafter {} accepted {} for {}", who->name, make.name, player->getName());
        tellAccept(*who, *board.active);
        return true;
    }

    auto& board = gBoard[who->charId];
    pruneQueue(*who, board);
    if (alreadyQueued(board, player->id, make.name))
    {
        return true;
    }
    const auto offer = crafter::offerQueue(board.active.has_value(), static_cast<int>(board.waiting.size()));
    if (offer.act == crafter::QueueAct::Full)
    {
        ShowInfoFmt("bots: crafter {} declined {} for {} (queue full)", who->name, make.name, player->getName());
        tell(*who, player->getName(), "I already have three people waiting. Try again in a bit.");
        return true;
    }
    const bool coming = sameZone(PChar, player->id) != nullptr;
    auto       job    = requestFrom(make, player, coming);
    if (offer.act == crafter::QueueAct::Queue)
    {
        board.waiting.push_back(std::move(job));
        ShowInfoFmt("bots: crafter {} queued {} for {} ({})", who->name, make.name, player->getName(), offer.place);
        tell(*who, player->getName(), fmt::format("You're number {} for {} {}. I'll get to you after this.", offer.place, crafter::craftArticle(make.name), make.name));
        return true;
    }
    board.active = std::move(job);
    ShowInfoFmt("bots: crafter {} accepted {} for {}", who->name, make.name, player->getName());
    tellAccept(*who, *board.active);
    return true;
}

} // namespace

void noteCrafterTrade(CCharEntity* PChar, CBasicPacket* packet)
{
    if (PChar == nullptr || packet == nullptr)
    {
        return;
    }
    const auto type = packet->getType();
    constexpr auto listType = static_cast<uint16>(PacketS2C::GP_SERV_COMMAND_ITEM_TRADE_LIST);
    constexpr auto resType  = static_cast<uint16>(PacketS2C::GP_SERV_COMMAND_ITEM_TRADE_RES);
    if (type != listType && type != resType)
    {
        return;
    }
    constexpr auto payload = sizeof(GP_SERV_HEADER);

    const auto it = gBoard.find(PChar->id);
    const bool jobLive = it != gBoard.end() && it->second.active && it->second.active->paid &&
                         (it->second.active->phase == kPhaseMats || it->second.active->phase == kPhaseHand);
    if (jobLive)
    {
        auto& job = *it->second.active;
        if (type == resType)
        {
            using Data     = GP_SERV_COMMAND_ITEM_TRADE_RES::PacketData;
            const auto who = packet->ref<uint32>(payload + offsetof(Data, UniqueNo));
            const auto kind = packet->ref<uint32>(payload + offsetof(Data, Kind));
            // Cancell and End can be pushed after the partner is already cleared.
            if (kind == static_cast<uint32>(GP_ITEM_TRADE_RES_KIND::Cancell) || kind == static_cast<uint32>(GP_ITEM_TRADE_RES_KIND::End))
            {
                if (who == job.playerId || PChar->activePlayerTradeTransaction() == nullptr)
                {
                    clearOffer(job);
                    // A cancel ends that window. A leftover spoil flag would refuse the next one.
                    job.handSpoil = false;
                }
                return;
            }
            auto* partner = PChar->tradePartner();
            if (partner == nullptr || partner->id != job.playerId)
            {
                return;
            }
            if (kind == static_cast<uint32>(GP_ITEM_TRADE_RES_KIND::Make) && who == job.playerId && job.phase == kPhaseMats)
            {
                job.playerMade = true;
            }
            else if (kind == static_cast<uint32>(GP_ITEM_TRADE_RES_KIND::Start))
            {
                clearOffer(job);
            }
            return;
        }

        auto* partner = PChar->tradePartner();
        if (partner == nullptr || partner->id != job.playerId)
        {
            return;
        }
        using Data      = GP_SERV_COMMAND_ITEM_TRADE_LIST::PacketData;
        const auto qty  = packet->ref<uint32>(payload + offsetof(Data, ItemNum));
        const auto id   = packet->ref<uint16>(payload + offsetof(Data, ItemNo));
        const auto slot = packet->ref<uint8>(payload + offsetof(Data, TradeIndex));
        if (job.phase == kPhaseHand)
        {
            // The player's side of a hand-off or a return. Anything they add is not ours to keep.
            if (qty > 0)
            {
                job.handSpoil = true;
            }
            return;
        }
        if (slot >= job.offer.size())
        {
            return;
        }
        job.playerMade = false;
        if (qty == 0)
        {
            job.offer[slot] = {};
            return;
        }
        job.offer[slot] = crafter::TradePiece{ id, qty };
        return;
    }

    const auto live = gOweLive.find(PChar->id);
    if (live == gOweLive.end())
    {
        return;
    }
    if (type == resType)
    {
        using Data     = GP_SERV_COMMAND_ITEM_TRADE_RES::PacketData;
        const auto who = packet->ref<uint32>(payload + offsetof(Data, UniqueNo));
        const auto kind = packet->ref<uint32>(payload + offsetof(Data, Kind));
        if ((kind == static_cast<uint32>(GP_ITEM_TRADE_RES_KIND::Cancell) || kind == static_cast<uint32>(GP_ITEM_TRADE_RES_KIND::End)) &&
            (who == live->second.playerId || PChar->activePlayerTradeTransaction() == nullptr))
        {
            live->second.spoil = false;
        }
        return;
    }
    if (type != listType)
    {
        return;
    }
    auto* partner = PChar->tradePartner();
    if (partner == nullptr || partner->id != live->second.playerId)
    {
        return;
    }
    using Data     = GP_SERV_COMMAND_ITEM_TRADE_LIST::PacketData;
    const auto qty = packet->ref<uint32>(payload + offsetof(Data, ItemNum));
    if (qty > 0)
    {
        live->second.spoil = true;
    }
}

auto crafterOwedQty(CCharEntity* PChar, const uint16 itemId) -> uint32
{
    if (PChar == nullptr || itemId == 0)
    {
        return 0;
    }
    ensureOwed(PChar, PChar->id);
    const auto it = gOwed.find(PChar->id);
    if (it == gOwed.end())
    {
        return 0;
    }
    auto qty = crafter::owedItemQty(it->second, itemId);
    // The active job's own materials are booked so a restart can return them, and this synth may use them.
    const auto job = gBoard.find(PChar->id);
    if (job == gBoard.end() || !job->second.active || !job->second.active->paid)
    {
        return qty;
    }
    for (const auto& row : holdingsOf(PChar, *job->second.active))
    {
        if (row.id == itemId)
        {
            qty = qty > row.qty ? qty - row.qty : 0;
        }
    }
    return qty;
}

void flagCrafters(std::vector<PoolEntry>& pool)
{
    if (!crafterBotsOn())
    {
        return;
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS crafter tinyint(3) unsigned NOT NULL DEFAULT 0");
    }

    std::map<uint32, uint8> saved;
    if (const auto rset = ([&]
                           {
                               bots::BotDbTimer t;
                               return db::preparedStmt("SELECT charid, crafter FROM bot_pool WHERE enabled = 1 AND key_bot = 0");
                           }()))
    {
        while (rset->next())
        {
            saved.emplace(rset->get<uint32>("charid"), rset->get<uint8>("crafter"));
        }
    }

    const auto citizens = citizenIds(pool);
    std::array<uint32, 8> held{};
    std::vector<uint32>   release;
    for (auto& entry : pool)
    {
        const auto was = saved.find(entry.charId);
        const auto craft = was == saved.end() ? uint8{ 0 } : was->second;
        const bool ok = craft >= 1 && craft <= 8 && entry.cohort == 0 && !entry.keyBot && !entry.sage && entry.charId != 0 && !citizens.contains(entry.charId);
        if (craft != 0 && !ok)
        {
            release.push_back(entry.charId);
            continue;
        }
        if (!ok)
        {
            continue;
        }
        const auto index = static_cast<uint8>(craft - 1);
        if (held[index] != 0)
        {
            release.push_back(entry.charId);
            continue;
        }
        held[index]    = entry.charId;
        entry.crafter  = craft;
    }
    if (!release.empty())
    {
        bots::BotDbTimer t;
        db::transaction([&]() { db::executeBulk("UPDATE bot_pool SET crafter = 0 WHERE charid = ?", release, [](const uint32 id) { return std::make_tuple(id); }); });
        ShowInfoFmt("bots: {} crafter rows released", release.size());
    }

    std::vector<PoolEntry*> open;
    for (auto& entry : pool)
    {
        if (entry.crafter != 0 || entry.cohort != 0 || entry.keyBot || entry.sage || entry.charId == 0 || citizens.contains(entry.charId))
        {
            continue;
        }
        open.push_back(&entry);
    }
    std::ranges::sort(open, [](const PoolEntry* a, const PoolEntry* b) { return a->name < b->name; });

    struct Stamp
    {
        uint32 charId;
        uint8  craft;
    };
    std::vector<Stamp> stamps;
    std::size_t        next = 0;
    for (uint8 craft = 1; craft <= 8; ++craft)
    {
        if (held[craft - 1] != 0 || next >= open.size())
        {
            continue;
        }
        auto* entry = open[next++];
        entry->crafter = craft;
        stamps.push_back(Stamp{ entry->charId, craft });
    }
    if (!stamps.empty())
    {
        if (!([&]
              {
                  bots::BotDbTimer t;
                  return db::transaction([&]()
                                         {
                                             db::executeBulk("UPDATE bot_pool SET crafter = ? WHERE charid = ? AND key_bot = 0", stamps,
                                                             [](const Stamp& row) { return std::make_tuple(row.craft, row.charId); });
                                         });
              }()))
        {
            ShowErrorFmt("bots: could not flag crafters");
            for (const auto& row : stamps)
            {
                for (auto& entry : pool)
                {
                    if (entry.charId == row.charId)
                    {
                        entry.crafter = 0;
                    }
                }
            }
            stamps.clear();
        }
    }
    for (const auto& row : stamps)
    {
        for (const auto& entry : pool)
        {
            if (entry.charId == row.charId)
            {
                ShowInfoFmt("bots: crafter {} ({})", entry.name, crafter::kCraftName[row.craft - 1]);
            }
        }
    }

    gChars.clear();
    gCraftOf.clear();
    std::size_t count = 0;
    for (const auto& entry : pool)
    {
        if (entry.crafter < 1 || entry.crafter > 8)
        {
            continue;
        }
        gChars.insert(entry.charId);
        gCraftOf.emplace(entry.charId, static_cast<uint8>(entry.crafter - 1));
        ++count;
    }
    if (count < 8)
    {
        ShowWarningFmt("bots: {} crafters flagged, want 8 (not enough ordinary pool rows)", count);
    }
}

auto isCrafterChar(const uint32 charId) -> bool
{
    return gChars.contains(charId);
}

auto crafterBot(const Bot& bot) -> bool
{
    return crafterBotsOn() && isCrafterChar(bot.charId);
}

auto crafterLoginPlace(const uint8 craft) -> std::optional<Place>
{
    if (craft < 1 || craft > 8)
    {
        return std::nullopt;
    }
    const auto zone = xi::ZoneId::LowerJeuno;
    if (!zoneLocal(zone) || zoneutils::GetZone(zone) == nullptr)
    {
        return std::nullopt;
    }
    return Place{ zone, spotPos(static_cast<uint8>(craft - 1)) };
}

auto crafterKeepsTrade(const Bot& bot) -> bool
{
    if (!crafterBot(bot))
    {
        return false;
    }
    auto*      PChar = bot.entity();
    const auto other = PChar != nullptr ? PChar->TradePending.entity.UniqueNo : 0;
    if (PChar != nullptr)
    {
        ensureOwed(PChar, bot.charId);
    }
    const auto it = gBoard.find(bot.charId);
    if (it == gBoard.end() || !it->second.active)
    {
        // Idle, with stacks booked for this player. Their window stays; anyone else's is declined.
        return other != 0 && owesPlayer(bot.charId, other);
    }
    const bool hand = it->second.active->phase == kPhaseHand;
    const bool mats = it->second.active->paid && it->second.active->phase == kPhaseMats;
    if (!hand && !mats)
    {
        return false;
    }
    // Grok merge fix round (agy #10): only the window with the player this hand-off is for. A bystander's request is
    // declined as usual, so it cannot sit on the crafter and block the offer.
    return other == 0 || other == it->second.active->playerId;
}

// Leaving the zone crit-fails an open synth and loses every ingredient. The outcome was
// already rolled when the synth started, so finish that commit and book the bag afterwards.
// craftState still names the result after the commit. A process kill cannot do this.
void settlePaidSynth(Bot& bot, CCharEntity* PChar, Request& job)
{
    if (PChar == nullptr || !job.paid || job.phase != kPhaseWait)
    {
        return;
    }
    const bool open = PChar->animation == xi::Animation::Synth || PChar->activeTransaction<SynthTransaction>() != nullptr;
    if (open && PChar->loc.zone != nullptr)
    {
        synthutils::sendSynthDone(PChar);
        ShowInfoFmt("bots: crafter {} finished the open synth for {} on logout", bot.name, job.item);
    }
    if (job.madeId != 0 || PChar->craftState().recipeId() != job.recipeId)
    {
        return;
    }
    const auto outcome = PChar->craftState().result();
    if (outcome != SynthesisOutcome::NQ && outcome != SynthesisOutcome::HQ1 && outcome != SynthesisOutcome::HQ2 &&
        outcome != SynthesisOutcome::HQ3)
    {
        return;
    }
    const auto tier = PChar->craftState().resultTier(outcome);
    if (tier.itemId == 0 || heldCount(PChar, tier.itemId) == 0)
    {
        return;
    }
    job.madeId  = tier.itemId;
    job.madeQty = std::max<uint32>(1, tier.qty);
}

void crafterForget(Bot& bot)
{
    gOweLive.erase(bot.charId);
    const auto it = gBoard.find(bot.charId);
    if (it == gBoard.end())
    {
        return;
    }
    if (it->second.active)
    {
        auto& job = *it->second.active;
        if (job.paid)
        {
            auto* PChar = bot.entity();
            if (PChar != nullptr)
            {
                settlePaidSynth(bot, PChar, job);
            }
            // No entity: the last saved book is what a restart will offer. A baseline or a result means we still hold something.
            const bool holding = PChar != nullptr ? rememberOwed(PChar, bot.charId, job, true, &bot)
                                                  : (owesPlayer(bot.charId, job.playerId) || !job.baseline.empty() || job.madeId != 0);
            const auto art     = crafter::craftArticle(job.item);
            if (holding)
            {
                tell(bot, job.player, fmt::format("I have to go. I'll hold what I still have of {} {} and trade it the next time I see you.", art, job.item));
            }
            else
            {
                tell(bot, job.player, fmt::format("I have to go. Ask again for {} {}.", art, job.item));
                ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
            }
        }
        else
        {
            tellGiveUp(bot, job, job.madeId != 0);
            dropLeftovers(bot, bot.entity(), job);
        }
    }
    for (const auto& job : it->second.waiting)
    {
        tell(bot, job.player, fmt::format("I have to go. Ask again for {} {}.", crafter::craftArticle(job.item), job.item));
        ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
    }
    gBoard.erase(it);
}

void crafterSupply(Bot& bot, sol::state& lua, const timer::time_point tick)
{
    if (!crafterBot(bot))
    {
        return;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }
    const auto craft = gCraftOf.find(bot.charId);
    if (craft == gCraftOf.end())
    {
        return;
    }
    giveKit(bot, lua, PChar, craft->second, tick);
    const auto it = gBoard.find(bot.charId);
    if (it == gBoard.end() || !it->second.active || it->second.active->phase != kPhaseMats)
    {
        return;
    }
    grantMats(bot, lua, PChar, *it->second.active, tick);
}

void noteCrafterChat(std::vector<Bot>& online)
{
    if (!crafterBotsOn())
    {
        return;
    }
    std::vector<std::pair<std::string, std::string>> shouts;
    for (const auto& bot : online)
    {
        if (!crafterBot(bot))
        {
            continue;
        }
        for (const auto& heard : bot.heard)
        {
            if (!isShout(heard.kind) || heard.from.empty() || heard.text.empty())
            {
                continue;
            }
            const auto row = std::make_pair(heard.from, heard.text);
            if (std::ranges::find(shouts, row) == shouts.end())
            {
                shouts.push_back(row);
            }
        }
    }
    std::unordered_set<std::string> taken;
    for (const auto& [from, text] : shouts)
    {
        // A line nobody answered stays in heard, so chat can still see it.
        if (takeShout(online, from, text))
        {
            taken.insert(from + "\n" + text);
        }
    }
    if (!taken.empty())
    {
        for (auto& bot : online)
        {
            std::erase_if(bot.heard, [&](const Heard& heard)
                          { return isShout(heard.kind) && taken.contains(heard.from + "\n" + heard.text); });
        }
    }
    for (auto& bot : online)
    {
        if (!crafterBot(bot) || bot.entity() == nullptr)
        {
            continue;
        }
        ensureOwed(bot.entity(), bot.charId);
        if (gOwed[bot.charId].empty())
        {
            continue;
        }
        for (const auto& heard : bot.heard)
        {
            if (heard.from.empty() || (!isShout(heard.kind) && !isTell(heard.kind)))
            {
                continue;
            }
            auto* player = zoneutils::GetCharByName(heard.from);
            if (player == nullptr || isPoolChar(player->id) || !owesPlayer(bot.charId, player->id))
            {
                continue;
            }
            if (!gOweTold[bot.charId].insert(player->id).second)
            {
                continue;
            }
            tell(bot, player->getName(), "I still have items of yours. I'll trade them when you're next to me.");
            ShowInfoFmt("bots: crafter {} owes {} a hand-back", bot.name, player->getName());
        }
    }
}

// Trade booked stacks back once the owner is in this zone and the crafter is not on a request.
auto workOwed(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    ensureOwed(PChar, bot.charId);
    auto& book = gOwed[bot.charId];
    if (book.empty())
    {
        gOweLive.erase(bot.charId);
        return false;
    }

    // Same item id is fungible. Offer only the count that is not booked for someone else.
    const auto offerOf = [&](const uint32 playerId)
    {
        std::vector<crafter::TradePiece> out;
        for (const auto& row : crafter::owedFor(book, playerId))
        {
            const auto qty = crafter::owedOfferQty(heldCount(PChar, row.item), crafter::owedItemQty(book, row.item), row.qty);
            if (qty > 0)
            {
                out.push_back(crafter::TradePiece{ row.item, qty });
            }
        }
        return out;
    };
    const auto heldAny = [&](const uint32 playerId)
    {
        for (const auto& row : crafter::owedFor(book, playerId))
        {
            if (heldCount(PChar, row.item) != 0)
            {
                return true;
            }
        }
        return false;
    };

    uint32 targetId = 0;
    if (const auto live = gOweLive.find(bot.charId); live != gOweLive.end() && owesPlayer(bot.charId, live->second.playerId) &&
                                                     sameZone(PChar, live->second.playerId) != nullptr &&
                                                     (live->second.tradeMade || !offerOf(live->second.playerId).empty()))
    {
        targetId = live->second.playerId;
    }
    else
    {
        gOweLive.erase(bot.charId);
        float best = 1.0e9f;
        const auto nearer = [&](const uint32 playerId)
        {
            auto* who = sameZone(PChar, playerId);
            if (who == nullptr)
            {
                return;
            }
            const auto dist = distance(PChar->loc.p, who->loc.p);
            if (targetId == 0 || dist < best)
            {
                targetId = playerId;
                best     = dist;
            }
        };
        for (const auto& row : book)
        {
            if (!offerOf(row.player).empty())
            {
                nearer(row.player);
            }
        }
        // Nobody in range can be paid without taking another player's stacks. A player whose
        // booked items are simply gone is told, and that debt is dropped.
        if (targetId == 0)
        {
            for (const auto& row : book)
            {
                if (offerOf(row.player).empty() && !heldAny(row.player))
                {
                    nearer(row.player);
                }
            }
        }
    }
    if (targetId == 0)
    {
        return false;
    }
    auto* player = sameZone(PChar, targetId);
    if (player == nullptr)
    {
        return false;
    }
    const auto name = std::string(player->getName());
    gOweName[targetId] = name;

    auto& live = gOweLive[bot.charId];
    if (live.playerId != targetId)
    {
        live = OweLive{};
        live.playerId = targetId;
    }

    const bool inRange   = distance(PChar->loc.p, player->loc.p) < kTradeRange;
    const bool tradeOpen = PChar->activePlayerTradeTransaction() != nullptr;
    if (tradeOpen)
    {
        const auto* partner = PChar->tradePartner();
        if (partner != nullptr && partner->id != targetId)
        {
            declineTrade(bot, packets, PChar);
            return true;
        }
    }
    if (live.spoil && tradeOpen)
    {
        declineTrade(bot, packets, PChar);
        tell(bot, name, "Don't put items or gil in this trade. I'll offer your items again.");
        ShowInfoFmt("bots: crafter {} cancelled the owed hand-back to {} (player added items)", bot.name, name);
        live.spoil     = false;
        live.tradeMade = false;
        live.tradeAsked = false;
        return true;
    }

    if (live.tradeMade)
    {
        if (tradeOpen)
        {
            if (tick >= live.tradeAt + kTradeConfirm)
            {
                declineTrade(bot, packets, PChar);
                tell(bot, name, "You didn't take your items. I'll offer them again.");
                ShowInfoFmt("bots: crafter {} offering owed items to {} again (trade not confirmed)", bot.name, name);
                live.tradeMade  = false;
                live.tradeAsked = false;
            }
            return true;
        }
        std::vector<crafter::TradePiece> handed;
        for (const auto& row : live.before)
        {
            const auto now = heldCount(PChar, row.id);
            if (now < row.qty)
            {
                const auto qty = row.qty - now;
                crafter::oweSub(book, targetId, row.id, qty);
                handed.push_back(crafter::TradePiece{ row.id, qty });
            }
        }
        if (!handed.empty())
        {
            saveOwed(PChar, bot.charId);
            ShowInfoFmt("bots: crafter {} returned {} to {}", bot.name, gapPhrase(handed), name);
            if (crafter::owedFor(book, targetId).empty())
            {
                tell(bot, name, "That's everything I was holding for you.");
                gOweTold[bot.charId].erase(targetId);
                gOweLive.erase(bot.charId);
            }
            else
            {
                live.tradeMade  = false;
                live.tradeAsked = false;
                live.before.clear();
            }
            return true;
        }
        tell(bot, name, "The trade didn't go through. I'll offer your items again.");
        live.tradeMade  = false;
        live.tradeAsked = false;
        return true;
    }

    // Booked stacks that are not in the bag are not offered. Say so before opening a window.
    if (offerOf(targetId).empty() && !heldAny(targetId))
    {
        std::erase_if(book, [&](const crafter::OwedRow& row) { return row.player == targetId; });
        saveOwed(PChar, bot.charId);
        tell(bot, name, "I was holding items for you, but they are not in my bag any more.");
        ShowInfoFmt("bots: crafter {} could not return owed items to {} (not in bag)", bot.name, name);
        gOweTold[bot.charId].erase(targetId);
        gOweLive.erase(bot.charId);
        if (tradeOpen)
        {
            declineTrade(bot, packets, PChar);
        }
        return true;
    }

    if (!inRange)
    {
        walkTo(PChar, player->loc.p, kArrive, tick, "crafter", &bot, &packets);
        return true;
    }

    bots::stand(PChar);
    if (tradeOpen)
    {
        const auto rows = offerOf(targetId);
        if (rows.empty())
        {
            // Still in the bag, but booked for someone else: do not wipe this debt and do not hand it over.
            if (heldAny(targetId))
            {
                gOweLive.erase(bot.charId);
                declineTrade(bot, packets, PChar);
                return true;
            }
            std::erase_if(book, [&](const crafter::OwedRow& row) { return row.player == targetId; });
            saveOwed(PChar, bot.charId);
            tell(bot, name, "I was holding items for you, but they are not in my bag any more.");
            ShowInfoFmt("bots: crafter {} could not return owed items to {} (not in bag)", bot.name, name);
            gOweTold[bot.charId].erase(targetId);
            gOweLive.erase(bot.charId);
            declineTrade(bot, packets, PChar);
            return true;
        }
        live.before.clear();
        for (const auto& row : crafter::owedFor(book, targetId))
        {
            live.before.push_back(crafter::TradePiece{ row.item, heldCount(PChar, row.item) });
        }
        if (!sendTradeRows(bot, packets, PChar, rows))
        {
            declineTrade(bot, packets, PChar);
            live.before.clear();
            return true;
        }
        live.tradeMade = true;
        live.tradeAt   = tick;
        live.spoil     = false;
        return true;
    }

    if (takePlayerTrade(bot, packets, PChar, targetId, tradeOpen))
    {
        return true;
    }
    const bool pending = PChar->TradePending.entity.ActIndex != 0;
    if (!live.tradeAsked || (!pending && tick >= live.askedAt + std::chrono::seconds(15)))
    {
        sendTradeAsk(bot, packets, player);
        live.tradeAsked = true;
        live.askedAt    = tick;
    }
    return true;
}

void crafterHold(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (!crafterBot(bot) || PChar == nullptr)
    {
        return;
    }
    if (bot.activity != Activity::None)
    {
        stopActivity(bot, tick, "crafter");
    }
    if (bot.partyMeet)
    {
        clearPartyMeet(bot);
    }
    const auto board = gBoard.find(bot.charId);
    const bool busy  = board != gBoard.end() && board->second.active;
    if (!busy && workOwed(bot, packets, PChar, tick))
    {
        return;
    }
    workJob(bot, packets, PChar, tick);
}

} // namespace bots
