//
// CRAFTER_BOTS: one master crafter per craft, standing in Lower Jeuno, answering a real player's
// shout. CRAFTER_BOTS false: nothing is flagged, nobody answers, nobody is granted a kit.
// CRAFTER_FREE (default true while the bots are on) grants the materials. False asks for a trade
// and does not craft; the trade-in path is not built yet.
//

#include "bots.h"

#include "bot_crafter.h"
#include "bot_route.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/utils.h"

#include "map/entities/char_entity.h"
#include "map/items/craft_state.h"
#include "map/packets/c2s/0x032_trade_req.h"
#include "map/packets/c2s/0x033_trade_res.h"
#include "map/packets/c2s/0x034_trade_list.h"
#include "map/universal_container.h"
#include "map/utils/charutils.h"
#include "map/utils/itemutils.h"
#include "map/utils/zoneutils.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace bots
{

namespace
{

constexpr auto kGiveUp = std::chrono::minutes(5);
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
};

struct Board
{
    std::optional<Request>   active;
    std::vector<Request>     waiting;
};

std::unordered_map<uint32, Board> gBoard;

auto spotPos(const uint8 craft) -> position_t
{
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
    script += fmt::format("if not p:hasKeyItem({}) then p:addKeyItem({}) end\n", kKeyItem[craft], kKeyItem[craft]);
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
    if (const auto crystal = idOf(kCrystal[craft]); crystal != 0 && heldCount(PChar, crystal) < 12)
    {
        crystalId  = crystal;
        crystalQty = 12 - heldCount(PChar, crystal);
        script += fmt::format("p:addItem({{ id = {}, quantity = {}, silent = true }})\n", crystalId, crystalQty);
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
    logGrant(bot, kWay[craft]);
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
        if (heldCount(PChar, id) < count)
        {
            return false;
        }
    }
    return true;
}

void grantMats(Bot& bot, sol::state& lua, CCharEntity* PChar, Request& job, const timer::time_point tick)
{
    if (job.matsDone || !crafterFree() || tick < job.matsNext)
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
        const auto have = heldCount(PChar, id);
        if (have >= count)
        {
            continue;
        }
        const auto qty = count - have;
        script += fmt::format("p:addItem({{ id = {}, quantity = {}, silent = true }})\n", id, qty);
        granted.push_back(fmt::format("{} x{} for {}", itemLabel(id), qty, job.item));
        any = true;
    }
    if (job.keyItem != 0)
    {
        script += fmt::format("if not p:hasKeyItem({}) then p:addKeyItem({}) end\n", job.keyItem, job.keyItem);
        granted.push_back(fmt::format("key item {} for {}", job.keyItem, job.item));
    }
    if ((any || job.keyItem != 0) && !scriptOk(lua, script, bot.name))
    {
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

void tellAccept(const Bot& bot, const Request& job)
{
    const auto art = crafter::craftArticle(job.item);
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

void promote(Bot& bot, Board& board)
{
    board.active.reset();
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

void sendTradeItem(Bot& bot, PacketSystem& packets, const uint16 itemId, const uint8 slot, const uint32 qty)
{
    auto  list = makePacket<GP_CLI_COMMAND_TRADE_LIST>();
    auto* row  = list->as<GP_CLI_COMMAND_TRADE_LIST>();
    row->ItemNum    = qty == 0 ? 1 : qty;
    row->ItemNo     = itemId;
    row->ItemIndex  = slot;
    row->TradeIndex = 0;
    send(bot, packets, *list);

    auto  res  = makePacket<GP_CLI_COMMAND_TRADE_RES>();
    auto* kind = res->as<GP_CLI_COMMAND_TRADE_RES>();
    kind->Kind         = static_cast<uint32_t>(GP_CLI_COMMAND_TRADE_RES_KIND::Make);
    kind->TradeCounter = 0;
    send(bot, packets, *res);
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
            tell(bot, job.player, fmt::format("The synth for {} {} broke. Ask again if you want another try.", crafter::craftArticle(job.item), job.item));
            promote(bot, board);
            return;
        }
        const auto slot = findSlot(PChar, made);
        if (slot < 0)
        {
            tell(bot, job.player, fmt::format("I made {} {} but it isn't in my bag to trade.", crafter::craftArticle(job.item), job.item));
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
        return;
    }

    if (job.phase == kPhaseMats)
    {
        standAtSpot(bot, packets, PChar, tick);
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
                tell(bot, job.player, fmt::format("I couldn't start the synth for {} {}.", crafter::craftArticle(job.item), job.item));
                ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
                promote(bot, board);
            }
            return;
        }
        if (tick < job.synthNext || PChar->m_LastSynthTime + std::chrono::seconds(15) > tick)
        {
            if (late)
            {
                tell(bot, job.player, fmt::format("I couldn't start the synth for {} {}.", crafter::craftArticle(job.item), job.item));
                ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
                promote(bot, board);
            }
            return;
        }
        if (PChar->UContainer != nullptr && PChar->UContainer->GetType() != UCONTAINER_EMPTY)
        {
            if (late)
            {
                tell(bot, job.player, fmt::format("I couldn't start the synth for {} {}.", crafter::craftArticle(job.item), job.item));
                ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
                promote(bot, board);
            }
            return;
        }
        auto* bag = PChar->getStorage(xi::Container::Inventory);
        if (bag == nullptr || bag->GetFreeSlotsCount() < 1)
        {
            tell(bot, job.player, fmt::format("My bag is full, so I can't make {} {}.", crafter::craftArticle(job.item), job.item));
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
            tell(bot, job.player, fmt::format("I couldn't start the synth for {} {}.", crafter::craftArticle(job.item), job.item));
            ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
            promote(bot, board);
        }
        return;
    }

    if (job.phase != kPhaseHand)
    {
        return;
    }

    if (!inRange || player == nullptr)
    {
        if (late && PChar->activePlayerTradeTransaction() == nullptr)
        {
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
    if (job.tradeMade)
    {
        if (PChar->activePlayerTradeTransaction() != nullptr)
        {
            return;
        }
        // A stack that still holds older copies is a hand-off when the count dropped.
        if (heldCount(PChar, job.madeId) < job.madeHave)
        {
            ShowInfoFmt("bots: crafter {} handed {} to {}", bot.name, job.item, job.player);
            promote(bot, board);
            return;
        }
        tell(bot, job.player, fmt::format("The trade for {} {} didn't go through. Ask again if you still want it.", crafter::craftArticle(job.item), job.item));
        ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
        promote(bot, board);
        return;
    }

    if (PChar->activePlayerTradeTransaction() != nullptr)
    {
        const auto have = heldCount(PChar, job.madeId);
        const auto slot = findSlot(PChar, job.madeId);
        if (slot < 0 || have == 0)
        {
            ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
            tell(bot, job.player, fmt::format("I don't have {} {} in my bag any more.", crafter::craftArticle(job.item), job.item));
            promote(bot, board);
            return;
        }
        job.madeSlot = static_cast<uint8>(slot);
        job.madeHave = have;
        sendTradeItem(bot, packets, job.madeId, job.madeSlot, std::min(job.madeQty, have));
        job.tradeMade = true;
        return;
    }

    if (late)
    {
        tell(bot, job.player, fmt::format("I made {} {} but you didn't take the trade, so I'll move on.", crafter::craftArticle(job.item), job.item));
        ShowInfoFmt("bots: crafter {} gave up on {} for {}", bot.name, job.item, job.player);
        promote(bot, board);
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

    std::vector<std::array<uint8_t, 8>> needs;
    needs.reserve(makes.size());
    for (const auto& make : makes)
    {
        std::array<uint8_t, 8> row{};
        for (int i = 0; i < 8; ++i)
        {
            row[static_cast<std::size_t>(i)] = make.need[i];
        }
        needs.push_back(row);
    }
    const int picked = crafter::pickRecipe(folded, needs);
    if (picked < 0)
    {
        return false;
    }
    const auto& make  = makes[static_cast<std::size_t>(picked)];
    const int   craft = make.main;
    Bot*        who   = nullptr;
    for (auto& bot : online)
    {
        const auto have = gCraftOf.find(bot.charId);
        if (crafterBot(bot) && have != gCraftOf.end() && have->second == static_cast<uint8>(craft) && bot.entity() != nullptr)
        {
            who = &bot;
            break;
        }
    }
    if (who == nullptr)
    {
        return false;
    }
    auto* PChar = who->entity();
    ShowInfoFmt("bots: crafter {} heard {} ask for {}", who->name, player->getName(), make.name);

    bool shortSkill = false;
    for (int i = 0; i < 8; ++i)
    {
        if (make.need[i] == 0)
        {
            continue;
        }
        const auto have = static_cast<int>(PChar->RealSkills.skill[static_cast<uint8>(49 + i)] / 10);
        if (make.need[i] > have)
        {
            shortSkill = true;
        }
    }
    if (shortSkill)
    {
        ShowInfoFmt("bots: crafter {} declined {} for {} (above skill)", who->name, make.name, player->getName());
        tell(*who, player->getName(), fmt::format("I can't make {} {}. That's above my skill.", crafter::craftArticle(make.name), make.name));
        return true;
    }
    if (!crafterFree())
    {
        ShowInfoFmt("bots: crafter {} declined {} for {} (needs materials)", who->name, make.name, player->getName());
        tell(*who, player->getName(),
             fmt::format("I can make {} {}, but I need you to trade me the materials first.", crafter::craftArticle(make.name), make.name));
        return true;
    }

    auto& board = gBoard[who->charId];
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
    const auto it = gBoard.find(bot.charId);
    return it != gBoard.end() && it->second.active && it->second.active->phase == kPhaseHand;
}

void crafterForget(Bot& bot)
{
    const auto it = gBoard.find(bot.charId);
    if (it == gBoard.end())
    {
        return;
    }
    if (it->second.active)
    {
        tellGiveUp(bot, *it->second.active, it->second.active->madeId != 0);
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
    if (taken.empty())
    {
        return;
    }
    for (auto& bot : online)
    {
        std::erase_if(bot.heard, [&](const Heard& heard)
                      { return isShout(heard.kind) && taken.contains(heard.from + "\n" + heard.text); });
    }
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
    workJob(bot, packets, PChar, tick);
}

} // namespace bots
