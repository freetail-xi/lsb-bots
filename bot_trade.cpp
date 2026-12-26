//
// Fishing and crafting for a bot that is not in a party.
//
//   Both are trips, like gathering: start, one step per think, stop with a reason, then a rest.
//   The bot sends the same client packets a player would. It does not call StartFishing or
//   startSynth itself. The minigame result is a guess a person could make, and it misses.
//

#include "bots.h"
#include "bot_crafter.h"
#include "bot_craft_guide_data.h"
#include "bot_route.h"
#include "bot_trip_time.h"
#include "bot_unblock.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/macros.h"
#include "common/settings.h"
#include "common/utils.h"
#include "common/xirand.h"

#include "data/enums/item_flag.h"
#include "data/enums/skill_type.h"

#include "map/ai/ai_container.h"
#include "map/entities/char_entity.h"
#include "map/enums/chat_message_type.h"
#include "map/items.h"
#include "map/items/craft_state.h"
#include "map/items/item_usable.h"
#include "map/items/item_weapon.h"
#include "map/items/transactions/item_claim.h"
#include "map/packet_system.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/c2s/0x050_equip_set.h"
#include "map/packets/c2s/0x096_combine_ask.h"
#include "map/status_effect_container.h"
#include "map/universal_container.h"
#include "map/utils/charutils.h"
#include "map/utils/fishingutils.h"
#include "map/packets/c2s/0x110_fishing_2.h"
#include "map/utils/itemutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bots
{

namespace
{

constexpr float kStandNear = 4.0f;
constexpr auto  kTradeRest = std::chrono::minutes(10); // same rest gathering takes
// S415 R51: kTradeTrip moved to bot_trip_time.h. 14 of 33 craft trips and 9 of 34 fish trips died on the walk.
// R51c: the walk gets triptime::tradeWalkUntil (30 min); the first arrival resets the clock to tradeWorkUntil
// (15 min from there). R51 gave a flat 45 from the start, even with no walk.
constexpr uint8  kFishFree  = 3;
constexpr uint32 kBaitStock = 12; // one stack, bought before the trip the way a player does
constexpr uint32 kBaitLow   = 4;  // leave and restock while a few are left, instead of stopping empty
constexpr uint8 kCraft0    = static_cast<uint8>(xi::SkillType::Woodworking);

constexpr uint8 kFishWalk  = 0;
constexpr uint8 kFishBite  = 1;
constexpr uint8 kFishFight = 2;
constexpr uint8 kFishPause = 3;

constexpr uint8 kCraftWalk  = 0;
constexpr uint8 kCraftWork  = 1;
constexpr uint8 kCraftPause = 2;

// Home job picks the main craft. The rows the job names are WAR and PLD smithing, WHM and BLM
// alchemy or clothcraft, RNG woodworking, THF goldsmithing. The other jobs follow that.
// alt is the other craft a bit of the name may pick instead. Cooking is never a job's craft:
// another bit of the name adds it as a second craft, on any job ("cooks anywhere").
struct CraftJob
{
    xi::Job       job;
    xi::SkillType main;
    xi::SkillType alt;
};

constexpr CraftJob kCraftJobs[] = {
    { xi::Job::WAR, xi::SkillType::Smithing, xi::SkillType::None },
    { xi::Job::MNK, xi::SkillType::Bonecraft, xi::SkillType::None },
    { xi::Job::WHM, xi::SkillType::Alchemy, xi::SkillType::Clothcraft },
    { xi::Job::BLM, xi::SkillType::Alchemy, xi::SkillType::Clothcraft },
    { xi::Job::RDM, xi::SkillType::Alchemy, xi::SkillType::Clothcraft },
    { xi::Job::THF, xi::SkillType::Goldsmithing, xi::SkillType::None },
    { xi::Job::PLD, xi::SkillType::Smithing, xi::SkillType::None },
    { xi::Job::DRK, xi::SkillType::Smithing, xi::SkillType::None },
    { xi::Job::BST, xi::SkillType::Leathercraft, xi::SkillType::None },
    { xi::Job::BRD, xi::SkillType::Clothcraft, xi::SkillType::None },
    { xi::Job::RNG, xi::SkillType::Woodworking, xi::SkillType::None },
    { xi::Job::SAM, xi::SkillType::Smithing, xi::SkillType::None },
    { xi::Job::NIN, xi::SkillType::Goldsmithing, xi::SkillType::None },
    { xi::Job::DRG, xi::SkillType::Smithing, xi::SkillType::None },
    { xi::Job::SMN, xi::SkillType::Alchemy, xi::SkillType::Clothcraft },
    { xi::Job::BLU, xi::SkillType::Alchemy, xi::SkillType::None },
    { xi::Job::COR, xi::SkillType::Woodworking, xi::SkillType::None },
    { xi::Job::PUP, xi::SkillType::Smithing, xi::SkillType::None },
    { xi::Job::DNC, xi::SkillType::Clothcraft, xi::SkillType::None },
    { xi::Job::SCH, xi::SkillType::Alchemy, xi::SkillType::Clothcraft },
    { xi::Job::GEO, xi::SkillType::Alchemy, xi::SkillType::Clothcraft },
    { xi::Job::RUN, xi::SkillType::Smithing, xi::SkillType::None },
};

// Guild NPC positions from this server's zone data (data/zones/*/npcs.yaml), not from SQL.
// npc_list is gone. Smithing is Mevreauche for San d'Oria and Ghemp for everyone else.
struct Guild
{
    xi::SkillType craft;
    xi::ZoneId    zone;
    float         x;
    float         y;
    float         z;
    bool          sandoria; // only this nation's smiths stand here
    const char*   where;    // used when that zone is not loaded yet
};

constexpr Guild kGuilds[] = {
    { xi::SkillType::Woodworking, static_cast<xi::ZoneId>(231), -138.163f, 11.999f, 250.949f, false, "Northern San d'Oria" }, // Cheupirudaux
    { xi::SkillType::Smithing, static_cast<xi::ZoneId>(231), -193.584f, 11.000f, 148.655f, true, "Northern San d'Oria" },    // Mevreauche
    { xi::SkillType::Smithing, static_cast<xi::ZoneId>(237), -112.882f, 2.000f, 27.810f, false, "Metalworks" },             // Ghemp
    { xi::SkillType::Goldsmithing, static_cast<xi::ZoneId>(235), -190.605f, -6.814f, -59.432f, false, "Bastok Markets" },   // Reinberta
    { xi::SkillType::Clothcraft, static_cast<xi::ZoneId>(241), -38.243f, -1.250f, -120.954f, false, "Windurst Woods" },     // Ponono
    { xi::SkillType::Leathercraft, static_cast<xi::ZoneId>(230), -178.882f, -1.000f, 9.891f, false, "Southern San d'Oria" }, // Faulpie
    { xi::SkillType::Bonecraft, static_cast<xi::ZoneId>(241), -6.175f, -5.249f, -144.667f, false, "Windurst Woods" },       // Peshi Yohnts
    { xi::SkillType::Alchemy, static_cast<xi::ZoneId>(234), 126.768f, 2.017f, -0.234f, false, "Bastok Mines" },             // Abd-al-Raziq
    { xi::SkillType::Cooking, static_cast<xi::ZoneId>(238), -124.012f, -1.999f, 59.998f, false, "Windurst Waters" },        // Piketo-Puketo
};

// Cities, and the field zones a party standing in one would reach first. The same list as
// neighborZones in bot_ai.cpp. It lives in that file's anonymous namespace, so it is copied here.
auto neighborZones(const xi::ZoneId here) -> std::vector<xi::ZoneId>
{
    struct Row
    {
        uint16 zone;
        uint16 near[4];
    };
    static constexpr Row rows[] = {
        { 230, { 100, 101, 102, 140 } }, { 231, { 100, 101, 102, 140 } }, { 232, { 100, 101, 102, 140 } }, { 233, { 100, 101, 102, 140 } },
        { 234, { 106, 107, 108, 172 } }, { 235, { 106, 107, 108, 172 } }, { 236, { 106, 107, 108, 109 } }, { 237, { 106, 107, 108, 172 } },
        { 238, { 115, 116, 117, 145 } }, { 239, { 115, 116, 117, 192 } }, { 240, { 115, 116, 117, 118 } }, { 241, { 115, 116, 117, 145 } },
        { 242, { 115, 116, 117, 192 } }, { 243, { 105, 110, 120, 119 } }, { 244, { 105, 110, 120, 119 } }, { 245, { 110, 105, 120, 119 } },
        { 246, { 120, 110, 105, 119 } },
    };
    std::vector<xi::ZoneId> zones;
    const auto              id = static_cast<uint16>(here);
    for (const auto& row : rows)
    {
        if (row.zone == id)
        {
            for (const auto zoneId : row.near)
            {
                zones.push_back(static_cast<xi::ZoneId>(zoneId));
            }
            break;
        }
    }
    return zones;
}

struct Area
{
    xi::ZoneId                 zone{};
    uint8                      areaId{};
    uint8                      kind{}; // 0 whole zone, 1 cylinder, 2 polygon. Same as fishing_area.bound_type.
    uint8                      radius{};
    uint8                      height{};
    areavector_t               center{};
    std::vector<areavector_t>  bounds;
    std::string                area;
    std::string                zoneName;
};

struct Recipe
{
    uint32 id{}; // synth_recipes.ID
    uint16 crystal{};
    uint16 result{};
    uint16 ingredient[8]{};
    uint8  skill[8]{}; // Wood..Cook, skill ids 49..56
    uint32 keyItem{};
};

std::vector<Area>                gAreas;
std::unordered_set<uint16>       gRods;
std::unordered_set<uint16>       gBaits;
std::unordered_set<uint16>       gFish;
std::unordered_map<uint16, uint32> gPrice;
std::vector<Recipe>                     gRecipes;
std::unordered_map<uint32, const Recipe*> gRecipeById;
std::unordered_map<uint16, std::vector<const Recipe*>> gByResult;
std::unordered_map<std::string, std::vector<CraftMake>> gCraftByName;

constexpr int   kGuideRoom  = 3; // bots on one guild NPC, one recipe, or one fishing sub-area
constexpr uint8 kClaimGuild = 1;
constexpr uint8 kClaimArea  = 2;
constexpr uint8 kClaimRecipe = 3;

struct Claim
{
    uint32 charId{};
    uint8  kind{};
    uint32 key{};
};

std::vector<Claim> gClaims;

// (kind, key) packed, and how many of this char hold that slot. Duplicates stay counted.
auto claimSlot(const uint8 kind, const uint32 key) -> uint64
{
    return (static_cast<uint64>(kind) << 32) | key;
}

std::unordered_map<uint64, int>                         gClaimTotal;
std::unordered_map<uint32, std::unordered_map<uint64, int>> gClaimByChar;

void dropClaims(const uint32 charId)
{
    if (const auto who = gClaimByChar.find(charId); who != gClaimByChar.end())
    {
        for (const auto& [slot, n] : who->second)
        {
            if (const auto it = gClaimTotal.find(slot); it != gClaimTotal.end())
            {
                it->second -= n;
                if (it->second <= 0)
                {
                    gClaimTotal.erase(it);
                }
            }
        }
        gClaimByChar.erase(who);
    }
    std::erase_if(gClaims, [&](const Claim& claim) { return claim.charId == charId; });
}

void takeClaim(const uint32 charId, const uint8 kind, const uint32 key)
{
    gClaims.push_back(Claim{ charId, kind, key });
    const auto slot = claimSlot(kind, key);
    ++gClaimTotal[slot];
    ++gClaimByChar[charId][slot];
}

auto claimCount(const uint8 kind, const uint32 key, const uint32 self) -> int
{
    const auto slot = claimSlot(kind, key);
    const auto all  = gClaimTotal.find(slot);
    if (all == gClaimTotal.end())
    {
        return 0;
    }
    int mine = 0;
    if (const auto who = gClaimByChar.find(self); who != gClaimByChar.end())
    {
        if (const auto held = who->second.find(slot); held != who->second.end())
        {
            mine = held->second;
        }
    }
    return all->second - mine;
}
std::unordered_set<uint16>       gMats[8]; // crystal and ingredients of recipes whose main craft is this one
// craft index, skill level 0..110, item. Recipes whose cap is within 10 of that level. GIL_WAGE keep.
std::unordered_set<uint32>       gSoon;

auto soonPack(const int craftIndex, const int level, const uint16 itemId) -> uint32
{
    return (static_cast<uint32>(craftIndex) << 24) | (static_cast<uint32>(level) << 16) | itemId;
}

auto itemName(const uint16 id) -> std::string
{
    if (const auto* PItem = xi::items::lookup(id); PItem != nullptr)
    {
        return prettyName(PItem->getName());
    }
    return fmt::format("item {}", id);
}

auto zoneLabel(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone); PZone != nullptr)
    {
        return prettyName(PZone->getName());
    }
    return fmt::format("zone {}", static_cast<uint16>(zone));
}

auto nameHash(const std::string& name) -> uint32
{
    // FNV-1a. std::hash is not stable across runs, and the craft has to stay put.
    uint32 hash = 2166136261u;
    for (const unsigned char c : name)
    {
        hash ^= c;
        hash *= 16777619u;
    }
    return hash;
}

auto craftName(const uint8 skill) -> const char*
{
    switch (static_cast<xi::SkillType>(skill))
    {
        case xi::SkillType::Woodworking:
            return "woodworking";
        case xi::SkillType::Smithing:
            return "smithing";
        case xi::SkillType::Goldsmithing:
            return "goldsmithing";
        case xi::SkillType::Clothcraft:
            return "clothcraft";
        case xi::SkillType::Leathercraft:
            return "leathercraft";
        case xi::SkillType::Bonecraft:
            return "bonecraft";
        case xi::SkillType::Alchemy:
            return "alchemy";
        case xi::SkillType::Cooking:
            return "cooking";
        default:
            return "crafting";
    }
}

auto craftsFor(const Bot& bot) -> std::pair<xi::SkillType, xi::SkillType>
{
    const auto    hash = nameHash(bot.name);
    xi::SkillType main = xi::SkillType::Cooking;
    xi::SkillType alt  = xi::SkillType::None;
    for (const auto& row : kCraftJobs)
    {
        if (row.job == static_cast<xi::Job>(bot.job))
        {
            main = row.main;
            alt  = row.alt;
            break;
        }
    }
    if (alt != xi::SkillType::None && (hash & 1u) != 0)
    {
        main = alt;
    }
    xi::SkillType second = xi::SkillType::None;
    if ((hash & 2u) != 0 && main != xi::SkillType::Cooking)
    {
        second = xi::SkillType::Cooking;
    }
    if (bstCook(bot))
    {
        return { xi::SkillType::Cooking, xi::SkillType::None };
    }
    return { main, second };
}

auto guildFor(const xi::SkillType craft, const xi::Nation nation) -> const Guild*
{
    const Guild* fallback = nullptr;
    for (const auto& guild : kGuilds)
    {
        if (guild.craft != craft)
        {
            continue;
        }
        if (guild.sandoria)
        {
            if (nation == xi::Nation::Sandoria)
            {
                return &guild;
            }
            continue;
        }
        fallback = &guild;
    }
    return fallback;
}

auto isCrystal(const uint16 id) -> bool
{
    switch (static_cast<ITEMID>(id))
    {
        case ITEMID::FIRE_CRYSTAL:
        case ITEMID::ICE_CRYSTAL:
        case ITEMID::WIND_CRYSTAL:
        case ITEMID::EARTH_CRYSTAL:
        case ITEMID::LIGHTNING_CRYSTAL:
        case ITEMID::WATER_CRYSTAL:
        case ITEMID::LIGHT_CRYSTAL:
        case ITEMID::DARK_CRYSTAL:
        case ITEMID::DARK_CLUSTER:
        case ITEMID::INFERNO_CRYSTAL:
        case ITEMID::GLACIER_CRYSTAL:
        case ITEMID::CYCLONE_CRYSTAL:
        case ITEMID::TERRA_CRYSTAL:
        case ITEMID::PLASMA_CRYSTAL:
        case ITEMID::TORRENT_CRYSTAL:
        case ITEMID::AURORA_CRYSTAL:
        case ITEMID::TWILIGHT_CRYSTAL:
        case ITEMID::PYRE_CRYSTAL:
        case ITEMID::FROST_CRYSTAL:
        case ITEMID::VORTEX_CRYSTAL:
        case ITEMID::GEO_CRYSTAL:
        case ITEMID::BOLT_CRYSTAL:
        case ITEMID::FLUID_CRYSTAL:
        case ITEMID::GLIMMER_CRYSTAL:
        case ITEMID::SHADOW_CRYSTAL:
            return true;
        default:
            return false;
    }
}

auto freeSlots(CCharEntity* PChar) -> int
{
    auto* PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    return PBag != nullptr ? static_cast<int>(PBag->GetFreeSlotsCount()) : -1;
}

// Inventory only. getItemCount sums every container, which would let a mog safe "pay" for a synth.
auto held(CCharEntity* PChar, const uint16 itemId) -> uint32
{
    auto* PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (PBag == nullptr || itemId == 0)
    {
        return 0;
    }
    uint32 count = 0;
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        if (const auto* PItem = PBag->GetItem(slot); PItem != nullptr && PItem->getID() == itemId)
        {
            count += PItem->getQuantity();
        }
    }
    return count;
}

auto priceOf(const uint16 itemId) -> uint32
{
    // BaseSell 0 is a thing a vendor will not buy. Treat it as expensive so a priced ingredient wins.
    const auto it = gPrice.find(itemId);
    if (it == gPrice.end() || it->second == 0)
    {
        return 0xFFFFFFFFu;
    }
    return it->second;
}

auto levelOf(const CCharEntity* PChar, const uint8 craft) -> int
{
    return static_cast<int>(PChar->RealSkills.skill[craft] / 10);
}

// The craft's own column, and only when no other craft column is higher. -1 when this craft is not the main one.
auto mainCap(const Recipe& recipe, const uint8 craft) -> int
{
    const int index = static_cast<int>(craft) - static_cast<int>(kCraft0);
    if (index < 0 || index > 7)
    {
        return -1;
    }
    const int mine = recipe.skill[index];
    if (mine <= 0)
    {
        return -1;
    }
    for (const int other : recipe.skill)
    {
        if (other > mine)
        {
            return -1;
        }
    }
    return mine;
}

auto inBand(const Recipe& recipe, const uint8 craft, const int level) -> bool
{
    const int cap = mainCap(recipe, craft);
    return cap >= level && cap <= level + 10;
}

auto canMake(CCharEntity* PChar, const Recipe& recipe) -> bool
{
    if (!isCrystal(recipe.crystal) || held(PChar, recipe.crystal) < 1)
    {
        return false;
    }
    if (recipe.keyItem != 0 && !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(recipe.keyItem)))
    {
        return false;
    }
    if (const auto* PResult = xi::items::lookup(recipe.result);
        PResult != nullptr && PResult->hasFlag(xi::ItemFlag::Rare) && charutils::HasItem(PChar, recipe.result))
    {
        return false;
    }
    uint16 needId = 0;
    uint8  need   = 0;
    for (const auto itemId : recipe.ingredient)
    {
        if (itemId == 0)
        {
            continue;
        }
        if (itemId != needId)
        {
            if (needId != 0 && held(PChar, needId) < need)
            {
                return false;
            }
            needId = itemId;
            need   = 1;
        }
        else
        {
            ++need;
        }
    }
    return needId == 0 || held(PChar, needId) >= need;
}

// One missing ingredient of this recipe, the cheapest. 0 when the recipe is not short an item.
auto gapOf(CCharEntity* PChar, const Recipe& recipe) -> uint16
{
    uint16 best     = 0;
    uint32 bestCost = 0xFFFFFFFFu;
    auto   consider = [&](const uint16 itemId, const uint32 need)
    {
        if (itemId == 0 || need == 0 || held(PChar, itemId) >= need)
        {
            return;
        }
        const auto cost = priceOf(itemId);
        if (best == 0 || cost < bestCost || (cost == bestCost && itemId < best))
        {
            best     = itemId;
            bestCost = cost;
        }
    };

    consider(recipe.crystal, 1);
    uint16 needId = 0;
    uint8  need   = 0;
    for (const auto itemId : recipe.ingredient)
    {
        if (itemId == 0)
        {
            continue;
        }
        if (itemId != needId)
        {
            consider(needId, need);
            needId = itemId;
            need   = 1;
        }
        else
        {
            ++need;
        }
    }
    consider(needId, need);
    return best;
}

auto playerTalking(const Bot& bot) -> bool
{
    for (const auto& line : bot.heard)
    {
        if (line.kind != MESSAGE_SAY && line.kind != MESSAGE_NS_SAY && line.kind != MESSAGE_TELL)
        {
            continue;
        }
        if (line.from.empty() || lowerCase(line.from) == lowerCase(bot.name))
        {
            continue;
        }
        const auto* PSpeaker = zoneutils::GetCharByName(line.from);
        if (PSpeaker != nullptr && !isPoolChar(PSpeaker->id))
        {
            return true;
        }
    }
    return false;
}

void standUp(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    // Fish and synth are both refused while sitting or /healing. The sit packet is what a client sends.
    if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing) &&
        PChar->animation != xi::Animation::Healing)
    {
        PChar->StatusEffectContainer->DelStatusEffectSilent(xi::StatusEffect::Healing);
    }
    const auto anim = PChar->animation;
    if (bot.sitting || anim == xi::Animation::Sit || anim == xi::Animation::Healing ||
        (anim >= xi::Animation::Sitchair0 && anim <= xi::Animation::Sitchair10))
    {
        setSitting(bot, packets, false);
    }
}

auto busy(const Bot& bot, CCharEntity* PChar) -> bool
{
    return bot.citizen || bot.withPlayer || bot.shop.has_value() || PChar->PParty != nullptr || PChar->loc.zone == nullptr || PChar->PAI == nullptr ||
           PChar->PAI->IsEngaged() || PChar->inMogHouse() ||
           (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing));
}

auto firstWhole(const xi::ZoneId zone) -> int
{
    int id = -1;
    for (const auto& area : gAreas)
    {
        if (area.zone == zone && area.kind == 0)
        {
            id = id < 0 ? area.areaId : std::min(id, static_cast<int>(area.areaId));
        }
    }
    return id;
}

// A whole-zone row marks no water, so the cast goes from wherever the bot stands. In a city that is the
// auction house or a shop floor, so cities fish only from a bounded area.
auto wholeZoneInCity(const Area& area) -> bool
{
    if (area.kind != 0)
    {
        return false;
    }
    auto* PZone = zoneutils::GetZone(area.zone);
    return PZone != nullptr && (static_cast<uint16>(PZone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;
}

// A later sub-area never wins once GetFishingArea has already returned a whole-zone row.
auto serverWouldUse(const Area& area) -> bool
{
    if (area.kind == 0)
    {
        return true;
    }
    const int whole = firstWhole(area.zone);
    return whole < 0 || static_cast<int>(area.areaId) < whole;
}

auto insideArea(const Area& area, const position_t& pos) -> bool
{
    const areavector_t point{ pos.x, pos.y, pos.z };
    if (area.kind == 1)
    {
        return fishingutils::isInsideCylinder(area.center, point, area.radius, area.height);
    }
    if (area.kind == 2 && area.bounds.size() >= 3)
    {
        std::vector<areavector_t> copy = area.bounds;
        return fishingutils::isInsidePoly(copy.data(), static_cast<int>(copy.size()), point, area.center.y, area.height);
    }
    return false;
}

auto edgePoint(const Area& area) -> std::optional<position_t>
{
    if (!serverWouldUse(area) || area.kind == 0)
    {
        return std::nullopt;
    }

    auto at = [&](const float x, const float z) -> std::optional<position_t>
    {
        position_t pos{};
        pos.x        = x;
        pos.y        = area.center.y;
        pos.z        = z;
        pos.rotation = xirand::GetRandomNumber<uint8>(255);
        if (!insideArea(area, pos))
        {
            return std::nullopt;
        }
        return pos;
    };

    if (area.kind == 1)
    {
        const float reach = area.radius < 4 ? 0.0f : static_cast<float>(area.radius) - 3.0f;
        const float angle = xirand::GetRandomNumber(0.0f, 6.2831855f);
        if (auto pos = at(area.center.x + std::cos(angle) * reach, area.center.z + std::sin(angle) * reach))
        {
            return pos;
        }
        return at(area.center.x, area.center.z);
    }

    if (area.bounds.size() < 3)
    {
        return std::nullopt;
    }
    float sx = 0.0f;
    float sz = 0.0f;
    for (const auto& bound : area.bounds)
    {
        sx += bound.x;
        sz += bound.z;
    }
    sx /= static_cast<float>(area.bounds.size());
    sz /= static_cast<float>(area.bounds.size());
    if (auto pos = at(sx, sz))
    {
        return pos;
    }
    for (const auto& bound : area.bounds)
    {
        if (auto pos = at(sx + (bound.x - sx) * 0.45f, sz + (bound.z - sz) * 0.45f))
        {
            return pos;
        }
    }
    return std::nullopt;
}

struct Stand
{
    xi::ZoneId  zone{};
    std::string zoneName;
    std::string area;
    position_t  spot{};
    position_t  look{};
    bool        lookAt{};
    bool        travel{};
};

auto campIn(const xi::ZoneId zone, const uint8 level) -> std::optional<position_t>
{
    std::vector<position_t> spots;
    for (const auto& camp : findCamps(level))
    {
        if (camp.zone == zone)
        {
            spots.push_back(camp.pos);
        }
    }
    if (spots.empty())
    {
        return std::nullopt;
    }
    return spots[xirand::GetRandomNumber(spots.size())];
}

auto pickWater(CCharEntity* PChar) -> std::optional<Stand>
{
    tickprof::Span spot(tickprof::Part::Spot);
    const auto here = PChar->getZone();
    const auto near = neighborZones(here);

    std::vector<Stand> edgeHere;
    std::vector<Stand> zoneHere;
    std::vector<Stand> edgeAway;
    std::vector<Stand> zoneAway;

    auto addWhole = [&](const Area& area, std::vector<Stand>& into, const bool travel)
    {
        if (area.kind != 0 || !serverWouldUse(area) || wholeZoneInCity(area))
        {
            return;
        }
        position_t spot = PChar->loc.p;
        if (travel)
        {
            // A whole-zone row has no shore. A camp in that zone is a real place; 0,0,0 is not.
            const auto camp = campIn(area.zone, PChar->GetMLevel());
            if (!camp)
            {
                return;
            }
            spot = *camp;
        }
        into.push_back(Stand{ area.zone, area.zoneName, area.area, spot, {}, false, travel });
    };

    for (const auto& area : gAreas)
    {
        const bool home = area.zone == here;
        const bool away = !home && std::ranges::find(near, area.zone) != near.end();
        if (!home && !away)
        {
            continue;
        }
        if (area.kind == 0)
        {
            addWhole(area, home ? zoneHere : zoneAway, !home);
            continue;
        }
        if (auto spot = edgePoint(area))
        {
            position_t look{};
            look.x = area.center.x;
            look.y = area.center.y;
            look.z = area.center.z;
            (home ? edgeHere : edgeAway).push_back(Stand{ area.zone, area.zoneName, area.area, *spot, look, true, !home });
        }
    }

    const std::vector<Stand>* picked = nullptr;
    if (!edgeHere.empty())
    {
        picked = &edgeHere;
    }
    else if (!zoneHere.empty())
    {
        picked = &zoneHere;
    }
    else if (!edgeAway.empty())
    {
        picked = &edgeAway;
    }
    else if (!zoneAway.empty())
    {
        picked = &zoneAway;
    }
    if (picked == nullptr)
    {
        return std::nullopt;
    }
    return (*picked)[xirand::GetRandomNumber(picked->size())];
}

auto usableRod(CItem* PItem, const uint8 level) -> bool
{
    auto* PWeapon = dynamic_cast<CItemWeapon*>(PItem);
    if (PWeapon == nullptr || PWeapon->getSkillType() != xi::SkillType::Fishing || !gRods.contains(PWeapon->getID()))
    {
        return false;
    }
    return PWeapon->getReqLvl() <= level;
}

auto usableBait(CItem* PItem, const uint8 level) -> bool
{
    auto* PWeapon = dynamic_cast<CItemWeapon*>(PItem);
    if (PWeapon == nullptr || PWeapon->getSkillType() != xi::SkillType::Fishing || !gBaits.contains(PWeapon->getID()))
    {
        return false;
    }
    return PWeapon->getReqLvl() <= level;
}

auto gearSlot(CCharEntity* PChar, const bool rod, const uint16 prefer = 0) -> uint8
{
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return ERROR_SLOTID;
    }
    const auto level = PChar->GetMLevel();
    if (prefer != 0)
    {
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            auto* PItem = PBag->GetItem(slot);
            if (PItem != nullptr && PItem->getID() == prefer && (rod ? usableRod(PItem, level) : usableBait(PItem, level)))
            {
                return slot;
            }
        }
    }
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        auto* PItem = PBag->GetItem(slot);
        if (PItem == nullptr)
        {
            continue;
        }
        if (rod ? usableRod(PItem, level) : usableBait(PItem, level))
        {
            return slot;
        }
    }
    return ERROR_SLOTID;
}

// Equipped ammo is no longer in the bag. Counting the bag only made a full stack look like "no bait"
// on the cast after it was equipped.
auto baitHeld(CCharEntity* PChar) -> uint32
{
    if (PChar == nullptr)
    {
        return 0;
    }
    const auto level = PChar->GetMLevel();
    uint32     count = 0;
    if (auto* PBag = PChar->getStorage(xi::Container::Inventory))
    {
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            auto* PItem = PBag->GetItem(slot);
            if (PItem != nullptr && usableBait(PItem, level))
            {
                count += PItem->getQuantity();
            }
        }
    }
    if (auto* PAmmo = PChar->getEquip(SLOT_AMMO); PAmmo != nullptr && usableBait(PAmmo, level))
    {
        count += PAmmo->getQuantity();
    }
    return count;
}

auto tackleHeld(CCharEntity* PChar, const uint16 itemId) -> uint32
{
    uint32 count = held(PChar, itemId);
    if (PChar == nullptr || itemId == 0)
    {
        return count;
    }
    if (const auto* PRod = PChar->getEquip(SLOT_RANGED); PRod != nullptr && PRod->getID() == itemId)
    {
        count += PRod->getQuantity();
    }
    if (const auto* PBait = PChar->getEquip(SLOT_AMMO); PBait != nullptr && PBait->getID() == itemId)
    {
        count += PBait->getQuantity();
    }
    return count;
}

auto rodHeld(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (usableRod(PChar->getEquip(SLOT_RANGED), PChar->GetMLevel()))
    {
        return true;
    }
    return gearSlot(PChar, true) != ERROR_SLOTID;
}

void sendEquip(Bot& bot, PacketSystem& packets, const uint8 slot, const SLOTTYPE equip)
{
    auto  packet = makePacket<GP_CLI_COMMAND_EQUIP_SET>();
    auto* gear   = packet->as<GP_CLI_COMMAND_EQUIP_SET>();
    gear->PropertyItemIndex = slot;
    gear->EquipKind         = static_cast<uint8>(equip);
    gear->Category          = static_cast<uint8>(xi::Container::Inventory);
    send(bot, packets, *packet);
}

auto equipFishing(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    const auto level      = PChar->GetMLevel();
    const auto preferRod  = bot.fishing && bot.fishing->guide ? bot.fishing->guideRod : 0;
    const auto preferBait = bot.fishing && bot.fishing->guide ? bot.fishing->guideBait : 0;
    if (!usableRod(PChar->getEquip(SLOT_RANGED), level))
    {
        const auto slot = gearSlot(PChar, true, preferRod);
        if (slot == ERROR_SLOTID)
        {
            return false;
        }
        sendEquip(bot, packets, slot, SLOT_RANGED);
    }
    const auto* equippedBait = PChar->getEquip(SLOT_AMMO);
    const bool  baitOk       = usableBait(PChar->getEquip(SLOT_AMMO), level) &&
                        (preferBait == 0 || (equippedBait != nullptr && equippedBait->getID() == preferBait));
    if (!baitOk)
    {
        const auto slot = gearSlot(PChar, false, preferBait);
        if (slot == ERROR_SLOTID)
        {
            return false;
        }
        sendEquip(bot, packets, slot, SLOT_AMMO);
    }
    return usableRod(PChar->getEquip(SLOT_RANGED), level) && usableBait(PChar->getEquip(SLOT_AMMO), level);
}

void sendFish(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const GP_CLI_COMMAND_FISHING_2_MODE mode, const int32 para, const int32 para2)
{
    auto  packet = makePacket<GP_CLI_COMMAND_FISHING_2>();
    auto* fish   = packet->as<GP_CLI_COMMAND_FISHING_2>();
    fish->UniqueNo = PChar->id;
    fish->ActIndex = PChar->targid;
    fish->mode     = static_cast<int8_t>(mode);
    fish->para     = para;
    fish->para2    = para2;
    send(bot, packets, *packet);
}

void sendCast(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
    auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
    action->UniqueNo = PChar->id;
    action->ActIndex = PChar->targid;
    action->ActionID = GP_CLI_COMMAND_ACTION_ACTIONID::Fish;
    send(bot, packets, *packet);
}

// Give up, then release. Release alone while a fish is hooked is the same give-up, but the client
// sends the end packet first and the token has to be clear before the release.
void releaseLine(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (!PChar->isFishing())
    {
        return;
    }
    if (PChar->fishingToken != 0)
    {
        sendFish(bot, packets, PChar, GP_CLI_COMMAND_FISHING_2_MODE::RequestEndMiniGame, 200, 0);
    }
    if (PChar->isFishing())
    {
        sendFish(bot, packets, PChar, GP_CLI_COMMAND_FISHING_2_MODE::RequestRelease, 0, 0);
    }
}

// Leave the water for a vendor when the stack is low or the rod is gone. The trip stays; shopping runs first.
auto restockTackle(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    if (!settingOr<bool>("bots.SHOPPING", false) || PChar == nullptr)
    {
        return false;
    }
    releaseLine(bot, packets, PChar);
    // The guide names its rod. Any other trip buys the rod that just broke, or the next one this level can use.
    const uint16 rod  = !bot.fishing ? 0 : bot.fishing->guide && bot.fishing->guideRod != 0 ? bot.fishing->guideRod : bot.fishing->rodId;
    const uint16 bait = bot.fishing && bot.fishing->guide ? bot.fishing->guideBait : 0;
    if (!shopForFishing(bot, PChar, rod, bait))
    {
        return false;
    }
    // The 15 minutes used to keep running at the vendor, so the trip ended on the walk back.
    if (bot.fishing && bot.fishing->restockAt == timer::time_point{})
    {
        bot.fishing->restockAt = timer::now();
    }
    return true;
}

void noteCatch(const Bot& bot, CCharEntity* PChar)
{
    if (PChar->hookedFish == nullptr)
    {
        return;
    }
    const auto kind = PChar->hookedFish->successtype;
    const auto id   = static_cast<uint16>(PChar->hookedFish->catchid);
    if (kind == FISHINGSUCCESSTYPE_CATCHSMALL || kind == FISHINGSUCCESSTYPE_CATCHLARGE || kind == FISHINGSUCCESSTYPE_CATCHITEM ||
        kind == FISHINGSUCCESSTYPE_CATCHLEGEND || kind == FISHINGSUCCESSTYPE_CATCHSMALL_CUSTOM || kind == FISHINGSUCCESSTYPE_CATCHLARGE_CUSTOM)
    {
        const auto name = id == static_cast<uint16>(ITEMID::GIL) ? std::string("gil") : itemName(id);
        ShowInfoFmt("bots: {} caught {}", bot.name, name);
    }
    else if (kind == FISHINGSUCCESSTYPE_CATCHMOB || kind == FISHINGSUCCESSTYPE_CATCHMOB_CUSTOM)
    {
        ShowInfoFmt("bots: {} caught a monster", bot.name);
    }
    else if (kind == FISHINGSUCCESSTYPE_CATCHCHEST)
    {
        ShowInfoFmt("bots: {} caught a chest", bot.name);
    }
}

// Skill against the fish's level. Clamped so it is never a sure thing and never hopeless.
auto reelFor(CCharEntity* PChar, fishresponse_t* PFish, int32& para, int32& para2) -> int
{
    const int skill = fishingutils::GetFishingSkill(PChar);
    const int fish  = PFish->catchlevel;
    int       chance = 50 + (skill - fish) * 4;
    chance           = std::clamp(chance, 8, 92);
    const bool success = xirand::GetRandomNumber<uint32>(100) < static_cast<uint32>(chance);
    if (success)
    {
        // para 0..4 is a catch. ReelCheck can still snap the line or the rod after that.
        para  = 0;
        para2 = static_cast<int32>(PFish->special);
    }
    else if (skill + 5 < fish)
    {
        para  = 10; // 5..20: lost, low skill
        para2 = 0;
    }
    else
    {
        para  = 50; // 21..100: the line breaks
        para2 = 0;
    }

    int seconds = PFish->timelimit;
    seconds     = std::clamp(seconds, 4, 40);
    if (success)
    {
        return std::max(4, seconds / 2) + static_cast<int>(xirand::GetRandomNumber(0, std::max(1, seconds - seconds / 2)));
    }
    return 3 + static_cast<int>(xirand::GetRandomNumber(0, std::max(1, seconds / 2 - 2)));
}

// FISH_DEBUG (off): one line per cast, hook check, and reel, to see where catches fail on a test server.
auto fishDebug() -> bool
{
    static const bool on = settingOr<bool>("bots.FISH_DEBUG", false);
    return on;
}

auto beginCast(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    auto& trip = *bot.fishing;
    if (trip.casts >= trip.castLimit)
    {
        stopFishing(bot, packets, tick, fmt::format("{} casts", trip.castLimit));
        return false;
    }
    if (freeSlots(PChar) < kFishFree)
    {
        stopFishing(bot, packets, tick, "fewer than 3 free slots");
        return false;
    }
    standUp(bot, packets, PChar);
    if (const auto* PRod = PChar->getEquip(SLOT_RANGED); PRod != nullptr)
    {
        trip.rodId = PRod->getID();
    }
    if (PChar->animation != xi::Animation::None)
    {
        return true; // still sitting or mid-action; the trip clock still applies
    }
    if (baitHeld(PChar) < kBaitLow || !rodHeld(PChar))
    {
        if (restockTackle(bot, packets, PChar))
        {
            return true;
        }
        if (baitHeld(PChar) == 0)
        {
            stopFishing(bot, packets, tick, "no bait");
            return false;
        }
        if (!rodHeld(PChar))
        {
            stopFishing(bot, packets, tick, trip.broke ? "rod broken" : "no rod");
            return false;
        }
    }
    if (!equipFishing(bot, packets, PChar))
    {
        if (restockTackle(bot, packets, PChar))
        {
            return true;
        }
        const bool rod  = rodHeld(PChar);
        const bool bait = baitHeld(PChar) > 0;
        stopFishing(bot, packets, tick, trip.broke ? "rod broken" : rod && !bait ? "no bait" : !rod ? "no rod" : "no bait");
        return false;
    }

    sendCast(bot, packets, PChar);
    if (PChar->animation != xi::Animation::NewFishingStart)
    {
        stopFishing(bot, packets, tick, "cannot fish");
        return false;
    }

    ++trip.casts;
    trip.phase = kFishBite;
    if (fishDebug())
    {
        const auto* PRod  = PChar->getEquip(SLOT_RANGED);
        const auto* PBait = PChar->getEquip(SLOT_AMMO);
        ShowInfoFmt("bots: fishdbg {} cast {} rod {} bait {} skill {} hookDelay {} anim {}", bot.name, trip.casts, PRod != nullptr ? PRod->getID() : 0,
                    PBait != nullptr ? PBait->getID() : 0, fishingutils::GetFishingSkill(PChar), PChar->hookDelay, static_cast<int>(PChar->animation));
    }
    // hookDelay is earth seconds. The check is refused earlier than hookDelay - 2, so wait the whole delay plus a moment.
    const int react = 1 + static_cast<int>(xirand::GetRandomNumber(0, 3));
    trip.next       = tick + std::chrono::seconds(std::max<int>(1, PChar->hookDelay) + react);
    return true;
}

auto guildKey(const xi::SkillType craft, const xi::Nation nation) -> uint32
{
    const auto* guild = guildFor(craft, nation);
    const auto  zone  = guild != nullptr ? static_cast<uint16>(guild->zone) : static_cast<uint16>(0);
    return (static_cast<uint32>(craft) << 16) | zone;
}

// The one item this recipe is short, when exactly one item id is short. 0 otherwise.
auto onlyShort(CCharEntity* PChar, const Recipe& recipe) -> uint16
{
    uint16 ids[9]{};
    uint8  need[9]{};
    uint8  count = 0;
    auto   add   = [&](const uint16 itemId)
    {
        if (itemId == 0 || count >= 9)
        {
            return;
        }
        for (uint8 i = 0; i < count; ++i)
        {
            if (ids[i] == itemId)
            {
                ++need[i];
                return;
            }
        }
        ids[count]  = itemId;
        need[count] = 1;
        ++count;
    };
    add(recipe.crystal);
    for (const auto itemId : recipe.ingredient)
    {
        add(itemId);
    }
    uint16 gap = 0;
    for (uint8 i = 0; i < count; ++i)
    {
        if (held(PChar, ids[i]) >= need[i])
        {
            continue;
        }
        if (gap != 0)
        {
            return 0;
        }
        gap = ids[i];
    }
    return gap;
}

auto stepsFor(const uint8 craft) -> std::span<const craftguide::Step>
{
    switch (static_cast<int>(craft) - static_cast<int>(kCraft0))
    {
        case 0:
            return std::span<const craftguide::Step>(craftguide::kWood);
        case 1:
            return std::span<const craftguide::Step>(craftguide::kSmith);
        case 2:
            return std::span<const craftguide::Step>(craftguide::kGold);
        case 3:
            return std::span<const craftguide::Step>(craftguide::kCloth);
        case 4:
            return std::span<const craftguide::Step>(craftguide::kLeather);
        case 5:
            return std::span<const craftguide::Step>(craftguide::kBone);
        case 6:
            return std::span<const craftguide::Step>(craftguide::kAlchemy);
        case 7:
            return std::span<const craftguide::Step>(craftguide::kCook);
        default:
            break;
    }
    return {};
}

struct SynthPick
{
    bool   ok{};
    bool   guide{};
    bool   guideBuy{}; // short exactly one item an NPC sells
    uint8  craft{};
    uint8  guideFrom{};
    uint8  guideTo{};
    Recipe recipe{};
    uint16 missing{};
    // S415 R51e: the recipe `missing` belongs to. The generic branch sets only `missing` (recipe stays empty), and a cook
    // pick's recipe can sit beside a second craft's gap; the UNBLOCK_GRANTS grant sizes and un-skips by this one.
    Recipe missRecipe{};
};

// S415 R51e: the recipe behind a pick's gap, for the grant (missRecipe, else the pick's own recipe), or null.
auto gapRecipe(const SynthPick& pick) -> const Recipe*
{
    return unblock::gapRecipeOf(pick.missRecipe, pick.recipe);
}

auto sellsToVendor(const uint16 id) -> bool
{
    const auto price = gPrice.find(id);
    return price != gPrice.end() && price->second > 0;
}

// A fish the guide says this fishing skill can hook.
auto catchableFish(const uint16 id, const int skill) -> bool
{
    if (id == 0 || !gFish.contains(id))
    {
        return false;
    }
    for (const auto& step : craftguide::kFish)
    {
        if (step.fishId == id && skill >= step.fromLevel && skill <= step.toLevel)
        {
            return true;
        }
    }
    return false;
}

// Pet food, then food the bot can use, then a recipe that eats a fish this skill can catch,
// then anything a vendor buys. A catchable fish ranks above the others in the same group,
// so the fish is cooked before it is sold. Skill-up still wins inside one number.
auto cookRank(const Recipe& recipe, const int fishSkill) -> int
{
    bool fish = false;
    for (const auto id : recipe.ingredient)
    {
        if (catchableFish(id, fishSkill))
        {
            fish = true;
            break;
        }
    }
    if (recipe.result >= 17016 && recipe.result <= 17023)
    {
        return fish ? 9 : 8;
    }
    if (const auto* PItem = xi::items::lookup(recipe.result);
        PItem != nullptr && dynamic_cast<const CItemUsable*>(PItem) != nullptr && !PItem->hasFlag(xi::ItemFlag::Scroll))
    {
        return fish ? 7 : 6;
    }
    if (fish)
    {
        return 4;
    }
    if (sellsToVendor(recipe.result))
    {
        return 2;
    }
    return 1;
}

// Count one ingredient the way canMake does. Crystal is not included: no vendor stocks one.
auto cookPieces(const Recipe& recipe, uint16* ids, uint8* need) -> uint8
{
    uint8 count = 0;
    for (const auto itemId : recipe.ingredient)
    {
        if (itemId == 0 || count >= 8)
        {
            continue;
        }
        uint8 at = 0;
        for (; at < count; ++at)
        {
            if (ids[at] == itemId)
            {
                ++need[at];
                break;
            }
        }
        if (at == count)
        {
            ids[count]  = itemId;
            need[count] = 1;
            ++count;
        }
    }
    return count;
}

// Every ingredient is held, sold, or a fish this skill can catch. The crystal is a drop, not a shelf.
auto cookSupplied(CCharEntity* PChar, const Recipe& recipe, const int fishSkill) -> bool
{
    uint16 ids[8]{};
    uint8  need[8]{};
    const auto count = cookPieces(recipe, ids, need);
    for (uint8 i = 0; i < count; ++i)
    {
        if (held(PChar, ids[i]) >= need[i] || shopSells(ids[i]) || catchableFish(ids[i], fishSkill))
        {
            continue;
        }
        return false;
    }
    return true;
}

// A fish still has to be caught. A recipe the vendors cover comes first, so the synth is not waiting on a trip.
auto cookWaitingOnFish(CCharEntity* PChar, const Recipe& recipe, const int fishSkill) -> bool
{
    uint16 ids[8]{};
    uint8  need[8]{};
    const auto count = cookPieces(recipe, ids, need);
    for (uint8 i = 0; i < count; ++i)
    {
        if (held(PChar, ids[i]) >= need[i] || shopSells(ids[i]))
        {
            continue;
        }
        if (catchableFish(ids[i], fishSkill))
        {
            return true;
        }
    }
    return false;
}

auto pickSynth(CCharEntity* PChar, const xi::SkillType main, const xi::SkillType second, const Bot& bot) -> SynthPick
{
    tickprof::Span spot(tickprof::Part::Spot);
    SynthPick  pick;
    const bool supplyOn  = settingOr<bool>("bots.CRAFT_SUPPLY", false);
    const auto supplyNow = timer::now();
    auto       skipped   = [&](const uint32 id) -> bool
    {
        if (!supplyOn || id == 0)
        {
            return false;
        }
        for (const auto& row : bot.supply.skip)
        {
            if (row.id == id && supplyNow < row.until)
            {
                return true;
            }
        }
        return false;
    };
    // PLAYER_ITEMS asked for this result. Do not fall through to a skill-up recipe.
    if (playerItemsOn() && bot.wantRecipe != 0)
    {
        const auto made = gRecipeById.find(bot.wantRecipe);
        if (made != gRecipeById.end() && canMake(PChar, *made->second))
        {
            uint8 craft = 0;
            for (int i = 0; i < 8; ++i)
            {
                if (mainCap(*made->second, static_cast<uint8>(kCraft0 + i)) >= 0)
                {
                    craft = static_cast<uint8>(kCraft0 + i);
                    break;
                }
            }
            if (craft != 0)
            {
                pick.ok     = true;
                pick.craft  = craft;
                pick.recipe = *made->second;
                return pick;
            }
        }
        pick.ok = false;
        if (made != gRecipeById.end())
        {
            pick.recipe     = *made->second;
            pick.missing    = gapOf(PChar, *made->second);
            pick.missRecipe = *made->second; // S415 R51e
        }
        return pick;
    }
    if (supplyOn && bot.supply.source == kSupplyCraft && bot.supply.via != 0)
    {
        const auto found = gRecipeById.find(bot.supply.via);
        if (found != gRecipeById.end() && canMake(PChar, *found->second))
        {
            const auto* made  = found->second;
            uint8       craft = 0;
            if (mainCap(*made, static_cast<uint8>(main)) >= 0)
            {
                craft = static_cast<uint8>(main);
            }
            else if (second != xi::SkillType::None && mainCap(*made, static_cast<uint8>(second)) >= 0)
            {
                craft = static_cast<uint8>(second);
            }
            if (craft != 0)
            {
                pick.ok      = true;
                pick.craft   = craft;
                pick.recipe  = *made;
                pick.missing = 0;
                return pick;
            }
        }
    }
    uint32    missCost = 0xFFFFFFFFu;
    auto      consider = [&](const xi::SkillType craft)
    {
        if (craft == xi::SkillType::None)
        {
            return;
        }
        const auto craftId = static_cast<uint8>(craft);
        const int  level   = levelOf(PChar, craftId);
        const bool cook = craft == xi::SkillType::Cooking && bstCook(bot);
        const int fishSkill = cook ? fishingutils::GetFishingSkill(PChar) : 0;
        const auto rankOf   = [&](const Recipe& recipe) { return cook ? cookRank(recipe, fishSkill) : 0; };
        if (settingOr<bool>("bots.CRAFT_GUIDE", false))
        {
            if (claimCount(kClaimGuild, guildKey(craft, PChar->profile.nation), PChar->id) >= kGuideRoom)
            {
                return;
            }
            const Recipe*           made      = nullptr;
            const craftguide::Step* madeStep  = nullptr;
            int                     madeCrowd = kGuideRoom;
            int                     madeCap   = -1;
            int                     madeRank  = -1;
            const Recipe*           buy       = nullptr;
            const craftguide::Step* buyStep   = nullptr;
            int                     buyCrowd  = kGuideRoom;
            int                     buyRank   = -1;
            uint32                  buyCost   = 0xFFFFFFFFu;
            uint16                  buyGap    = 0;
            for (const auto& step : stepsFor(craftId))
            {
                if (level < step.fromLevel || level > step.toLevel)
                {
                    continue;
                }
                const auto found = gRecipeById.find(step.recipeId);
                if (found == gRecipeById.end())
                {
                    continue;
                }
                const auto* recipe = found->second;
                // Overlapping bands stay in the table. A cap more than 10 above this skill mostly
                // breaks and does not skill up, so it is never a guide pick.
                const int cap = mainCap(*recipe, craftId);
                if (cap < 0 || cap > level + 10)
                {
                    continue;
                }
                if (skipped(step.recipeId))
                {
                    continue;
                }
                const int crowd = claimCount(kClaimRecipe, step.recipeId, PChar->id);
                if (crowd >= kGuideRoom)
                {
                    continue;
                }
                const int rank = rankOf(*recipe);
                if (canMake(PChar, *recipe))
                {
                    const bool better = made == nullptr || rank > madeRank ||
                                        (rank == madeRank && (crowd < madeCrowd ||
                                                              (crowd == madeCrowd && (cap > madeCap || (cap == madeCap && recipe->id < made->id)))));
                    if (better)
                    {
                        made      = recipe;
                        madeStep  = &step;
                        madeCrowd = crowd;
                        madeCap   = cap;
                        madeRank  = rank;
                    }
                }
                else if (made == nullptr && settingOr<bool>("bots.SHOPPING", false))
                {
                    const auto gap = onlyShort(PChar, *recipe);
                    if (gap == 0 || !shopSells(gap))
                    {
                        continue;
                    }
                    const auto cost   = priceOf(gap);
                    const bool better = buy == nullptr || rank > buyRank ||
                                        (rank == buyRank && (crowd < buyCrowd ||
                                                             (crowd == buyCrowd && (cost < buyCost || (cost == buyCost && recipe->id < buy->id)))));
                    if (better)
                    {
                        buy      = recipe;
                        buyStep  = &step;
                        buyCrowd = crowd;
                        buyRank  = rank;
                        buyCost  = cost;
                        buyGap   = gap;
                    }
                }
            }
            if (made != nullptr && madeStep != nullptr)
            {
                pick.ok        = true;
                pick.guide     = true;
                pick.craft     = craftId;
                pick.recipe    = *made;
                pick.missing   = 0;
                pick.guideFrom = madeStep->fromLevel;
                pick.guideTo   = madeStep->toLevel;
                return;
            }
            if (buy != nullptr && buyStep != nullptr)
            {
                pick.guide     = true;
                pick.guideBuy  = true;
                pick.craft     = craftId;
                pick.recipe     = *buy;
                pick.missing    = buyGap;
                pick.missRecipe = *buy; // S415 R51e
                pick.guideFrom = buyStep->fromLevel;
                pick.guideTo   = buyStep->toLevel;
                return;
            }
        }
        std::vector<const Recipe*> ready;
        int                        bestCap  = -1;
        int                        bestRank = -1;
        int                        missRank = -1;
        int                        missCap  = -1;
        for (const auto& recipe : gRecipes)
        {
            if (skipped(recipe.id) || !inBand(recipe, craftId, level))
            {
                continue;
            }
            if (canMake(PChar, recipe))
            {
                const int cap  = mainCap(recipe, craftId);
                const int rank = rankOf(recipe);
                if (rank > bestRank || (rank == bestRank && cap > bestCap))
                {
                    bestRank = rank;
                    bestCap  = cap;
                    ready.clear();
                }
                if (rank == bestRank && cap == bestCap)
                {
                    ready.push_back(&recipe);
                }
            }
            else if (!pick.ok)
            {
                if (cook && !cookSupplied(PChar, recipe, fishSkill))
                {
                    continue;
                }
                const auto gap = gapOf(PChar, recipe);
                if (gap == 0)
                {
                    continue;
                }
                // A fish the shop does not sell is caught on the fishing trip, not remembered as a farm.
                if (cook && knownFish(gap) && !shopSells(gap))
                {
                    continue;
                }
                const auto cost = priceOf(gap);
                const int  rank = rankOf(recipe);
                const int  cap  = mainCap(recipe, craftId);
                const bool crystalNow = cook && held(PChar, recipe.crystal) > 0;
                const bool crystalWas = cook && pick.recipe.crystal != 0 && held(PChar, pick.recipe.crystal) > 0;
                const bool fishNow    = cook && cookWaitingOnFish(PChar, recipe, fishSkill);
                const bool fishWas    = cook && pick.recipe.id != 0 && cookWaitingOnFish(PChar, pick.recipe, fishSkill);
                const bool ranked     = rank > missRank || (rank == missRank && (cap > missCap ||
                                                              (cap == missCap && (cost < missCost || (cost == missCost && gap < pick.missing)))));
                const bool better = cook
                                        ? pick.missing == 0 || (crystalNow && !crystalWas) ||
                                              (crystalNow == crystalWas && ((!fishNow && fishWas) || (fishNow == fishWas && ranked)))
                                        : pick.missing == 0 || cost < missCost || (cost == missCost && gap < pick.missing);
                if (better)
                {
                    pick.missing    = gap;
                    pick.missRecipe = recipe; // S415 R51e: the gap's own recipe, cook or not
                    missCost        = cost;
                    if (cook)
                    {
                        pick.recipe = recipe;
                        missRank    = rank;
                        missCap     = cap;
                    }
                }
            }
        }
        if (!ready.empty())
        {
            pick.ok      = true;
            pick.craft   = craftId;
            pick.recipe  = *ready[xirand::GetRandomNumber(ready.size())];
            pick.missing = 0;
        }
    };

    consider(main);
    if (!pick.ok && !pick.guideBuy)
    {
        consider(second);
    }
    return pick;
}

auto assignSlots(CCharEntity* PChar, const Recipe& recipe, uint8& crystalSlot, uint8* itemSlots, uint8& itemCount) -> bool
{
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return false;
    }
    std::vector<uint32> used(static_cast<size_t>(PBag->GetSize()) + 1, 0);
    std::vector<uint16> reserved;
    auto                take = [&](const uint16 itemId) -> int
    {
        // Stacks booked for another player sit on the earliest slots and are not this synth's ingredients.
        // Applied once per id; later takes of the same id see them already marked used.
        if (std::ranges::find(reserved, itemId) == reserved.end())
        {
            reserved.push_back(itemId);
            uint32 skip = crafterOwedQty(PChar, itemId);
            if (skip > 0)
            {
                for (uint8 slot = 1; slot <= PBag->GetSize() && skip > 0; ++slot)
                {
                    const auto* PItem = PBag->GetItem(slot);
                    if (PItem == nullptr || PItem->getID() != itemId || PItem->isBusy())
                    {
                        continue;
                    }
                    const auto avail = PItem->getQuantity() > used[slot] ? PItem->getQuantity() - used[slot] : 0;
                    const auto hold  = skip < avail ? skip : avail;
                    used[slot] += hold;
                    skip -= hold;
                }
            }
        }
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            const auto* PItem = PBag->GetItem(slot);
            if (PItem == nullptr || PItem->getID() != itemId || PItem->isBusy())
            {
                continue;
            }
            if (used[slot] >= PItem->getQuantity())
            {
                continue;
            }
            ++used[slot];
            return slot;
        }
        return -1;
    };

    const int crystal = take(recipe.crystal);
    if (crystal < 0)
    {
        return false;
    }
    crystalSlot = static_cast<uint8>(crystal);
    itemCount   = 0;
    for (const auto itemId : recipe.ingredient)
    {
        if (itemId == 0)
        {
            continue;
        }
        const int slot = take(itemId);
        if (slot < 0 || itemCount >= 8)
        {
            return false;
        }
        itemSlots[itemCount++] = static_cast<uint8>(slot);
    }
    return itemCount > 0;
}

void sendSynth(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const Recipe& recipe, const uint8 crystalSlot, const uint8* itemSlots, const uint8 itemCount)
{
    auto  packet = makePacket<GP_CLI_COMMAND_COMBINE_ASK>();
    auto* ask    = packet->as<GP_CLI_COMMAND_COMBINE_ASK>();
    ask->Crystal    = recipe.crystal;
    ask->CrystalIdx = crystalSlot;
    ask->Items      = itemCount;
    uint8 at = 0;
    for (const auto itemId : recipe.ingredient)
    {
        if (itemId == 0)
        {
            continue;
        }
        ask->ItemNo[at]  = itemId;
        ask->TableNo[at] = itemSlots[at];
        ++at;
    }
    send(bot, packets, *packet);
}

void finishSynth(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!bot.crafting || bot.crafting->phase != kCraftWork || PChar->animation == xi::Animation::Synth)
    {
        return;
    }
    auto&      trip    = *bot.crafting;
    const auto outcome = PChar->craftState().result();
    const char* word   = "break";
    std::string item;
    if (outcome == SynthesisOutcome::NQ || outcome == SynthesisOutcome::HQ1 || outcome == SynthesisOutcome::HQ2 || outcome == SynthesisOutcome::HQ3)
    {
        word = outcome == SynthesisOutcome::NQ ? "NQ" : "HQ";
        if (const auto id = PChar->craftState().resultTier(outcome).itemId; id != 0)
        {
            item = itemName(id);
        }
    }
    if (item.empty())
    {
        ShowInfoFmt("bots: {} synth {}", bot.name, word);
    }
    else
    {
        ShowInfoFmt("bots: {} synth {} {}", bot.name, word, item);
    }

    const auto now = PChar->RealSkills.skill[trip.craft];
    if (now > trip.skillBefore)
    {
        ShowInfoFmt("bots: {} {} skill up to {:.1f}", bot.name, craftName(trip.craft), now / 10.0);
    }
    ++trip.done;
    trip.phase = kCraftPause;
    trip.next  = tick + std::chrono::seconds(xirand::GetRandomNumber(3, 7));
}

// CRAFT_SUPPLY tallies. The census line is the only reader while a plan is in progress.
struct SupplyTally
{
    int npc{};
    int craft{};
    int gather{};
    int farm{};
    int ah{};
    int none{};
    int done{};
    int gave{};
};

SupplyTally gSupply{};

// S415 R51: the hourly craft line. Picks reach pickSynth; started made a trip. Needs come from gSupply.
struct CraftHour
{
    int         picks{};
    int         started{};
    SupplyTally needs{}; // gSupply at the last line
};
CraftHour gCraftHour{};

constexpr auto kSupplyFor = std::chrono::minutes(30);

void clearSupply(Bot& bot)
{
    const auto item = bot.supply.item;
    bot.supply.source = 0;
    bot.supply.item   = 0;
    bot.supply.recipe = 0;
    bot.supply.via    = 0;
    bot.supply.zone   = 0;
    bot.supply.kind   = 0;
    bot.supply.tool   = 0;
    bot.supply.hold   = 0;
    bot.supply.until  = {};
    if (item != 0 && bot.wantedItem == item)
    {
        bot.wantedItem = 0;
    }
}

void settleSupplyAt(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (bot.supply.item == 0 || bot.supply.source == 0 || !settingOr<bool>("bots.CRAFT_SUPPLY", false))
    {
        return;
    }
    if (PChar != nullptr && held(PChar, bot.supply.item) > bot.supply.hold)
    {
        ++gSupply.done;
        clearSupply(bot);
        return;
    }
    if (bot.supply.until != timer::time_point{} && tick >= bot.supply.until)
    {
        // A "none" plan already counted as given up when it was made.
        if (bot.supply.source != kSupplyNone)
        {
            ++gSupply.gave;
        }
        clearSupply(bot);
    }
}

void noteSkip(Bot& bot, const uint32 recipeId, const timer::time_point until)
{
    if (recipeId == 0)
    {
        return;
    }
    SupplySkip* slot = nullptr;
    const auto  now  = timer::now();
    for (auto& row : bot.supply.skip)
    {
        if (row.id == recipeId || row.until <= now)
        {
            slot = &row;
            break;
        }
    }
    if (slot == nullptr)
    {
        slot = &bot.supply.skip[0];
        for (auto& row : bot.supply.skip)
        {
            if (row.until < slot->until)
            {
                slot = &row;
            }
        }
    }
    slot->id    = recipeId;
    slot->until = until;
}

void countSupply(const uint8 source)
{
    switch (source)
    {
        case kSupplyNpc:    ++gSupply.npc; break;
        case kSupplyCraft:  ++gSupply.craft; break;
        case kSupplyGather: ++gSupply.gather; break;
        case kSupplyFarm:   ++gSupply.farm; break;
        case kSupplyAh:     ++gSupply.ah; break;
        case kSupplyNone:   ++gSupply.none; ++gSupply.gave; break;
        default:            break;
    }
}

void takeSupply(Bot& bot, CCharEntity* PChar, const uint16 itemId, const Recipe* recipe, const uint8 source, const timer::time_point now)
{
    clearSupply(bot);
    bot.supply.source = source;
    bot.supply.item   = itemId;
    bot.supply.recipe = recipe != nullptr ? recipe->id : 0;
    bot.supply.hold   = held(PChar, itemId);
    bot.supply.until  = now + kSupplyFor;
    if (sellLootOn() && recipe != nullptr)
    {
        // The supply plan ends with this one ingredient. The synth it is for still wants the others.
        sellloot::notePlan(bot.craftPlans, recipe->id, recipe->result, sellloot::kSupplyWant, partyLocalMs(now));
    }
    bot.wantedItem    = (source == kSupplyFarm || source == kSupplyAh) ? itemId : 0;
    countSupply(source);
}

void logSupply(const Bot& bot, const uint16 itemId, const Recipe* recipe, const char* source, const std::string& where)
{
    const auto made = recipe != nullptr && recipe->result != 0 ? itemName(recipe->result) : std::string("a recipe");
    ShowInfoFmt("bots: {} needs {} for {}: {} ({})", bot.name, itemName(itemId), made, source, where);
}

// The one missing ingredient, in the order NPC, intermediate craft, gather, farm, auction, give up.
// Called once per craft failure. A plan that is still running is left alone.
void planSupply(Bot& bot, CCharEntity* PChar, const uint16 itemId, const Recipe* recipe, const timer::time_point now)
{
    settleSupplyAt(bot, PChar, now);
    if (bot.supply.item == itemId && bot.supply.source != 0 && now < bot.supply.until)
    {
        return;
    }

    const bool shopping = settingOr<bool>("bots.SHOPPING", false);
    if (shopping && shopSells(itemId))
    {
        const auto           have = held(PChar, itemId);
        std::vector<ShopBuy> wants;
        if (have < 4)
        {
            wants.push_back(ShopBuy{ itemId, static_cast<uint16>(std::min<uint32>(4 - have, 99)) });
        }
        uint16 unsold = 0;
        if (!wants.empty() && shopForSupplies(bot, PChar, wants, unsold))
        {
            takeSupply(bot, PChar, itemId, recipe, kSupplyNpc, now);
            logSupply(bot, itemId, recipe, "npc", bot.shop ? zoneLabel(bot.shop->zone) : std::string("a shop"));
            return;
        }
    }

    const auto [main, second] = craftsFor(bot);
    const Recipe* heldRecipe  = nullptr;
    int           heldCap     = 999;
    bool          heldMain    = false;
    const Recipe* buyRecipe   = nullptr;
    int           buyCap      = 999;
    bool          buyMain     = false;
    std::vector<ShopBuy> buyWants;
    auto better = [](const bool isMain, const int cap, const uint32 id, const Recipe* other, const int otherCap, const bool otherMain) -> bool
    {
        if (other == nullptr)
        {
            return true;
        }
        if (isMain != otherMain)
        {
            return isMain;
        }
        if (cap != otherCap)
        {
            return cap < otherCap;
        }
        return id < other->id;
    };
    for (const auto& row : gRecipes)
    {
        if (row.result != itemId)
        {
            continue;
        }
        if (row.keyItem != 0 && !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(row.keyItem)))
        {
            continue;
        }
        int   cap    = -1;
        bool  isMain = false;
        uint8 craft  = 0;
        if (const int here = mainCap(row, static_cast<uint8>(main)); here >= 0)
        {
            cap    = here;
            craft  = static_cast<uint8>(main);
            isMain = true;
        }
        else if (second != xi::SkillType::None)
        {
            if (const int alt = mainCap(row, static_cast<uint8>(second)); alt >= 0)
            {
                cap   = alt;
                craft = static_cast<uint8>(second);
            }
        }
        if (cap < 0 || cap > levelOf(PChar, craft) + 10)
        {
            continue;
        }

        uint16 ids[9]{};
        uint8  need[9]{};
        uint8  count = 0;
        auto   add   = [&](const uint16 id)
        {
            if (id == 0 || count >= 9)
            {
                return;
            }
            for (uint8 i = 0; i < count; ++i)
            {
                if (ids[i] == id)
                {
                    ++need[i];
                    return;
                }
            }
            ids[count]  = id;
            need[count] = 1;
            ++count;
        };
        add(row.crystal);
        for (const auto id : row.ingredient)
        {
            add(id);
        }
        std::vector<ShopBuy> wants;
        bool                 ok  = true;
        bool                 buy = false;
        for (uint8 i = 0; i < count; ++i)
        {
            const auto have = held(PChar, ids[i]);
            if (have >= need[i])
            {
                continue;
            }
            if (!shopping || !shopSells(ids[i]))
            {
                ok = false;
                break;
            }
            buy              = true;
            const auto want  = std::max<uint32>(need[i], 4);
            wants.push_back(ShopBuy{ ids[i], static_cast<uint16>(std::min<uint32>(want - have, 99)) });
        }
        if (!ok)
        {
            continue;
        }
        if (!buy && better(isMain, cap, row.id, heldRecipe, heldCap, heldMain))
        {
            heldRecipe = &row;
            heldCap    = cap;
            heldMain   = isMain;
        }
        else if (buy && better(isMain, cap, row.id, buyRecipe, buyCap, buyMain))
        {
            buyRecipe = &row;
            buyCap    = cap;
            buyMain   = isMain;
            buyWants  = std::move(wants);
        }
    }

    const Recipe* chosen = nullptr;
    if (buyRecipe != nullptr)
    {
        uint16 unsold = 0;
        if (shopForSupplies(bot, PChar, buyWants, unsold))
        {
            chosen = buyRecipe;
        }
    }
    if (chosen == nullptr)
    {
        chosen = heldRecipe;
    }
    if (chosen != nullptr)
    {
        uint16 shown = 0;
        uint16 first = 0;
        auto   look  = [&](const uint16 id)
        {
            if (id == 0 || isCrystal(id))
            {
                return;
            }
            if (first == 0)
            {
                first = id;
            }
            if (shown == 0 && held(PChar, id) < 1)
            {
                shown = id;
            }
        };
        look(chosen->crystal);
        for (const auto id : chosen->ingredient)
        {
            look(id);
        }
        if (shown == 0)
        {
            shown = first != 0 ? first : chosen->result;
        }
        takeSupply(bot, PChar, itemId, recipe, kSupplyCraft, now);
        bot.supply.via = chosen->id;
        logSupply(bot, itemId, recipe, "craft", itemName(shown));
        return;
    }

    if (const auto spot = gatherSupply(PChar, itemId))
    {
        takeSupply(bot, PChar, itemId, recipe, kSupplyGather, now);
        bot.supply.zone = static_cast<uint16>(spot->zone);
        bot.supply.kind = spot->kind;
        bot.supply.tool = spot->tool;
        logSupply(bot, itemId, recipe, "gather", zoneLabel(spot->zone));
        return;
    }

    // S415 R51e (UNBLOCK_GRANTS): a farm source only when the farm can stand somewhere (farmSupplyZone: every dropper
    // zone held, past the on-foot cap, or unsafe is no source), so the plan can end "none" and the grant can fire.
    // Off: as before (any dropper the bot can camp is a farm source).
    const bool farmable = canFarmItem(PChar, itemId);
    if (const auto where = farmable ? farmSupplyZone(PChar, itemId, now) : std::nullopt; farmable && (where.has_value() || !unblockGrantsOn()))
    {
        takeSupply(bot, PChar, itemId, recipe, kSupplyFarm, now);
        logSupply(bot, itemId, recipe, "farm", where ? zoneLabel(*where) : std::string("a mob"));
        return;
    }

    if (matListed(PChar, itemId))
    {
        takeSupply(bot, PChar, itemId, recipe, kSupplyAh, now);
        logSupply(bot, itemId, recipe, "ah", "auction house");
        return;
    }

    takeSupply(bot, PChar, itemId, recipe, kSupplyNone, now);
    noteSkip(bot, recipe != nullptr ? recipe->id : 0, bot.supply.until);
    logSupply(bot, itemId, recipe, "none", "no source");
}

auto rememberGap(Bot& bot, CCharEntity* PChar, const uint16 itemId, const Recipe* recipe) -> void
{
    if (itemId == 0)
    {
        return;
    }
    if (PChar != nullptr && settingOr<bool>("bots.CRAFT_SUPPLY", false))
    {
        planSupply(bot, PChar, itemId, recipe, timer::now());
        return;
    }
    bot.wantedItem = itemId;
    ShowInfoFmt("bots: {} needs {} ({}) to craft", bot.name, itemName(itemId), itemId);
}

// S415 R51d (C, UNBLOCK_GRANTS, owner rule Dec 8): planSupply just gave up on a material ("none": no open vendor, no
// intermediate craft, gather, farm or AH source; 41 of 82 needs on 41.5.33, most after "Amulya is closed"). The bot is
// given what the recipe uses, the give-up and the recipe skip are dropped, and startCrafting picks again at once.
// One grant per bot per 30 min (bot_unblock.h). True when the item landed.
unblock::GrantLedger<timer::time_point> gGrants;

auto grantSupplyGap(Bot& bot, CCharEntity* PChar, const uint16 itemId, const Recipe* recipe, const timer::time_point now) -> bool
{
    if (!unblockGrantsOn() || PChar == nullptr || itemId == 0 || bot.supply.item != itemId || bot.supply.source != kSupplyNone ||
        !gGrants.due(PChar->id, unblock::GrantKind::CraftMaterial, now))
    {
        return false;
    }
    uint32 uses = 0;
    if (recipe != nullptr)
    {
        uses += recipe->crystal == itemId ? 1 : 0;
        for (const auto id : recipe->ingredient)
        {
            uses += id == itemId ? 1 : 0;
        }
    }
    const auto qty   = unblock::craftGrantQty(uses, held(PChar, itemId));
    auto       claim = ItemClaimTransaction::start(PChar);
    if (claim == nullptr || !claim->give(xi::Container::Inventory, itemId, qty, Silence::Yes).has_value() || !claim->commit())
    {
        return false;
    }
    gGrants.stamp(PChar->id, unblock::GrantKind::CraftMaterial, now);
    const auto made = recipe != nullptr && recipe->result != 0 ? itemName(recipe->result) : std::string("a recipe");
    ShowInfoFmt("bots: {} granted {} x{} (unblock: needs it for {}, no source)", bot.name, itemName(itemId), qty, made);
    if (recipe != nullptr)
    {
        for (auto& row : bot.supply.skip)
        {
            if (row.id == recipe->id)
            {
                row.until = {};
            }
        }
    }
    clearSupply(bot);
    return true;
}

auto craftMakesNamedHere(const std::string_view phrase) -> std::vector<CraftMake>
{
    if (phrase.size() < 3)
    {
        return {};
    }
    for (const auto& key : crafter::nameKeys(phrase))
    {
        const auto it = gCraftByName.find(key);
        if (it != gCraftByName.end())
        {
            return it->second;
        }
    }
    return {};
}

auto beginSynthById(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 recipeId) -> bool
{
    const auto it = gRecipeById.find(recipeId);
    if (it == gRecipeById.end() || PChar == nullptr)
    {
        return false;
    }
    uint8 crystalSlot = 0;
    uint8 itemSlots[8]{};
    uint8 itemCount = 0;
    if (!assignSlots(PChar, *it->second, crystalSlot, itemSlots, itemCount))
    {
        return false;
    }
    sendSynth(bot, packets, PChar, *it->second, crystalSlot, itemSlots, itemCount);
    return true;
}

} // namespace

// BST_SOLO: Cooking is this bot's craft. Main job BST, the job it logged in on, or a card
// that has not unlocked BST yet. Off, this is false and the job table stands.
auto bstCook(const Bot& bot) -> bool
{
    if (!bstSoloOn())
    {
        return false;
    }
    if (static_cast<xi::Job>(bot.job) == xi::Job::BST || cardJobOf(bot) == static_cast<uint8>(xi::Job::BST))
    {
        return true;
    }
    if (const auto* PChar = bot.entity(); PChar != nullptr && PChar->GetMJob() == xi::Job::BST)
    {
        return true;
    }
    return false;
}

void settleSupply(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    settleSupplyAt(bot, PChar, tick);
}

// S415 R51: one line per hour so a log pass can judge the craft weight: rolls that reached a pick, trips that
// started, and the "needs X" plans by source in that hour. ACTIVITIES or CRAFT_SUPPLY on; off, nothing prints.
static void craftHourCensus(const timer::time_point tick, const bool craftSupply)
{
    static timer::time_point next{};
    if (next == timer::time_point{})
    {
        next = tick + std::chrono::hours(1);
        return;
    }
    if (tick < next)
    {
        return;
    }
    next            = tick + std::chrono::hours(1);
    const auto& was = gCraftHour.needs;
    // S415 R51c: the needs come from planSupply, which only CRAFT_SUPPLY runs. Off, they are always 0: left out.
    if (craftSupply)
    {
        ShowInfoFmt("bots: craft: {} picks, {} started, needs by source: shop {}, craft {}, gather {}, farm {}, ah {}, none {} (last hour)",
                    gCraftHour.picks, gCraftHour.started, gSupply.npc - was.npc, gSupply.craft - was.craft, gSupply.gather - was.gather,
                    gSupply.farm - was.farm, gSupply.ah - was.ah, gSupply.none - was.none);
    }
    else
    {
        ShowInfoFmt("bots: craft: {} picks, {} started (last hour; needs need CRAFT_SUPPLY)", gCraftHour.picks, gCraftHour.started);
    }
    gCraftHour.picks   = 0;
    gCraftHour.started = 0;
    gCraftHour.needs   = gSupply;
}

void supplyCensus(const timer::time_point tick)
{
    const bool craftSupply = settingOr<bool>("bots.CRAFT_SUPPLY", false);
    if (craftSupply || settingOr<bool>("bots.ACTIVITIES", false))
    {
        craftHourCensus(tick, craftSupply);
    }
    if (!craftSupply)
    {
        return;
    }
    static timer::time_point next{};
    if (next == timer::time_point{})
    {
        next = tick + std::chrono::minutes(10);
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + std::chrono::minutes(10);
    ShowInfoFmt("bots: craft supply: npc {}, craft {}, gather {}, farm {}, ah {}, none {}, done {}, gave up {}", gSupply.npc, gSupply.craft,
                gSupply.gather, gSupply.farm, gSupply.ah, gSupply.none, gSupply.done, gSupply.gave);
}

void loadTradeData()
{
    gAreas.clear();
    gRods.clear();
    gBaits.clear();
    gFish.clear();
    gPrice.clear();
    gRecipes.clear();
    gRecipeById.clear();
    gByResult.clear();
    gCraftByName.clear();
    gClaims.clear();
    gClaimTotal.clear();
    gClaimByChar.clear();
    for (auto& mats : gMats)
    {
        mats.clear();
    }

    const auto areas = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT fa.zoneid, fa.areaid, fa.name AS area_name, fa.bound_type, fa.bound_height, "
                                "fa.bound_radius, fa.bounds, fa.center_x, fa.center_y, fa.center_z, fz.name AS zone_name "
                                "FROM fishing_area fa "
                                "LEFT JOIN fishing_zone fz ON fz.zoneid = fa.zoneid");
    }());
    if (!areas)
    {
        ShowWarningFmt("bots: fishing areas did not load");
    }
    FOR_DB_MULTIPLE_RESULTS(areas)
    {
        Area area;
        area.zone   = areas->get<xi::ZoneId>("zoneid");
        area.areaId = areas->get<uint8>("areaid");
        area.kind   = areas->get<uint8>("bound_type");
        area.height = areas->get<uint8>("bound_height");
        // The server stores the radius as uint8, so a larger column is truncated the same way.
        area.radius    = areas->get<uint8>("bound_radius");
        area.center.x  = areas->get<float>("center_x");
        area.center.y  = areas->get<float>("center_y");
        area.center.z  = areas->get<float>("center_z");
        area.area      = areas->get<std::string>("area_name");
        area.zoneName  = areas->isNull("zone_name") ? zoneLabel(area.zone) : prettyName(areas->get<std::string>("zone_name"));

        if (!areas->isNull("bounds"))
        {
            areavector_t temp[32]{};
            db::extractFromBlob(areas, "bounds", temp);
            size_t used = 0;
            for (size_t i = 0; i < 32; ++i)
            {
                if (temp[i].x != 0.0f || temp[i].y != 0.0f || temp[i].z != 0.0f)
                {
                    used = i + 1;
                }
            }
            area.bounds.assign(temp, temp + used);
        }
        gAreas.push_back(std::move(area));
    }

    const auto rods = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT rodid FROM fishing_rod");
    }());
    if (!rods)
    {
        ShowWarningFmt("bots: fishing rods did not load");
    }
    FOR_DB_MULTIPLE_RESULTS(rods)
    {
        gRods.insert(rods->get<uint16>("rodid"));
    }

    const auto baits = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT baitid FROM fishing_bait");
    }());
    if (!baits)
    {
        ShowWarningFmt("bots: fishing bait did not load");
    }
    FOR_DB_MULTIPLE_RESULTS(baits)
    {
        gBaits.insert(baits->get<uint16>("baitid"));
    }

    const auto fish = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT fishid FROM fishing_fish WHERE disabled = 0");
    }());
    if (!fish)
    {
        ShowWarningFmt("bots: fishing fish did not load");
    }
    FOR_DB_MULTIPLE_RESULTS(fish)
    {
        gFish.insert(fish->get<uint16>("fishid"));
    }

    const auto prices = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT itemid, BaseSell FROM item_basic");
    }());
    if (!prices)
    {
        ShowWarningFmt("bots: item prices did not load");
    }
    FOR_DB_MULTIPLE_RESULTS(prices)
    {
        gPrice[prices->get<uint16>("itemid")] = prices->get<uint32>("BaseSell");
    }

    // content_tag marks expansions past the 75 era. An empty tag is a recipe this server will accept.
    const auto recipes = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT ID, Wood, Smith, Gold, Cloth, Leather, Bone, Alchemy, Cook, Crystal, "
                                "Ingredient1, Ingredient2, Ingredient3, Ingredient4, Ingredient5, Ingredient6, "
                                "Ingredient7, Ingredient8, Result, KeyItem, ResultName "
                                "FROM synth_recipes "
                                "WHERE Desynth = 0 AND (content_tag IS NULL OR content_tag = '')");
    }());
    if (!recipes)
    {
        ShowWarningFmt("bots: synth recipes did not load");
    }
    FOR_DB_MULTIPLE_RESULTS(recipes)
    {
        Recipe recipe;
        recipe.id       = recipes->get<uint32>("ID");
        recipe.skill[0] = recipes->get<uint8>("Wood");
        recipe.skill[1] = recipes->get<uint8>("Smith");
        recipe.skill[2] = recipes->get<uint8>("Gold");
        recipe.skill[3] = recipes->get<uint8>("Cloth");
        recipe.skill[4] = recipes->get<uint8>("Leather");
        recipe.skill[5] = recipes->get<uint8>("Bone");
        recipe.skill[6] = recipes->get<uint8>("Alchemy");
        recipe.skill[7] = recipes->get<uint8>("Cook");
        recipe.crystal  = recipes->get<uint16>("Crystal");
        recipe.ingredient[0] = recipes->get<uint16>("Ingredient1");
        recipe.ingredient[1] = recipes->get<uint16>("Ingredient2");
        recipe.ingredient[2] = recipes->get<uint16>("Ingredient3");
        recipe.ingredient[3] = recipes->get<uint16>("Ingredient4");
        recipe.ingredient[4] = recipes->get<uint16>("Ingredient5");
        recipe.ingredient[5] = recipes->get<uint16>("Ingredient6");
        recipe.ingredient[6] = recipes->get<uint16>("Ingredient7");
        recipe.ingredient[7] = recipes->get<uint16>("Ingredient8");
        recipe.result  = recipes->get<uint16>("Result");
        recipe.keyItem = recipes->get<uint32>("KeyItem");
        const auto resultName = recipes->get<std::string>("ResultName");
        if (recipe.crystal == 0)
        {
            continue;
        }
        for (int craft = 0; craft < 8; ++craft)
        {
            const int cap = mainCap(recipe, static_cast<uint8>(kCraft0 + craft));
            if (cap < 0)
            {
                continue;
            }
            gMats[craft].insert(recipe.crystal);
            for (const auto itemId : recipe.ingredient)
            {
                if (itemId != 0)
                {
                    gMats[craft].insert(itemId);
                }
            }
            // inBand is cap in [level, level + 10], so this recipe is "soon" for levels cap-10 through cap.
            const int lo = std::max(0, cap - 10);
            const int hi = std::min(cap, 110);
            for (int level = lo; level <= hi; ++level)
            {
                if (recipe.crystal != 0)
                {
                    gSoon.insert(soonPack(craft, level, recipe.crystal));
                }
                for (const auto itemId : recipe.ingredient)
                {
                    if (itemId != 0)
                    {
                        gSoon.insert(soonPack(craft, level, itemId));
                    }
                }
            }
        }
        gRecipes.push_back(recipe);
        const auto folded = crafter::foldCraft(resultName);
        if (!folded.empty() && resultName.find("desynth") == std::string::npos)
        {
            CraftMake make;
            make.id      = recipe.id;
            make.result  = recipe.result;
            make.crystal = recipe.crystal;
            make.keyItem = recipe.keyItem;
            make.name    = resultName;
            for (int i = 0; i < 8; ++i)
            {
                make.ingredient[i] = recipe.ingredient[i];
                make.need[i]       = recipe.skill[i];
            }
            const int main = crafter::craftOwner(make.need);
            if (main >= 0)
            {
                make.main     = static_cast<uint8>(main);
                make.mainNeed = make.need[main];
                gCraftByName[folded].push_back(std::move(make));
            }
        }
    }
    for (const auto& recipe : gRecipes)
    {
        gRecipeById.emplace(recipe.id, &recipe);
        gByResult[recipe.result].push_back(&recipe);
    }

    ShowInfoFmt("bots: trade data: {} fishing areas, {} rods, {} baits, {} fish, {} recipes", gAreas.size(), gRods.size(), gBaits.size(), gFish.size(),
                gRecipes.size());

    if (settingOr<bool>("bots.CRAFT_GUIDE", false))
    {
        auto report = [](const char* name, const auto& steps, const uint16 dropped)
        {
            int loaded = 0;
            for (const auto& step : steps)
            {
                if (gRecipeById.contains(step.recipeId))
                {
                    ++loaded;
                }
            }
            ShowInfoFmt("bots: guide {}: {} steps loaded, {} dropped", name, loaded,
                        static_cast<int>(dropped) + static_cast<int>(steps.size()) - loaded);
        };
        report("woodworking", craftguide::kWood, craftguide::kWoodDropped);
        report("smithing", craftguide::kSmith, craftguide::kSmithDropped);
        report("goldsmithing", craftguide::kGold, craftguide::kGoldDropped);
        report("clothcraft", craftguide::kCloth, craftguide::kClothDropped);
        report("leathercraft", craftguide::kLeather, craftguide::kLeatherDropped);
        report("bonecraft", craftguide::kBone, craftguide::kBoneDropped);
        report("alchemy", craftguide::kAlchemy, craftguide::kAlchemyDropped);
        report("cooking", craftguide::kCook, craftguide::kCookDropped);
    }
    if (settingOr<bool>("bots.FISH_GUIDE", false))
    {
        int loaded = 0;
        for (const auto& step : craftguide::kFish)
        {
            const bool zone = std::ranges::any_of(gAreas, [&](const Area& area) { return static_cast<uint16>(area.zone) == step.zone; });
            if (zone && gFish.contains(step.fishId) && gRods.contains(step.rodId) && gBaits.contains(step.baitId))
            {
                ++loaded;
            }
        }
        ShowInfoFmt("bots: guide fishing: {} steps loaded, {} dropped", loaded,
                    static_cast<int>(craftguide::kFishDropped) + static_cast<int>(craftguide::kFish.size()) - loaded);
    }
}

auto tradeKept(const uint16 itemId) -> bool
{
    return gRods.contains(itemId) || gBaits.contains(itemId) || gFish.contains(itemId);
}

auto knownFishingRod(const uint16 itemId) -> bool
{
    return gRods.contains(itemId);
}

auto knownFishingBait(const uint16 itemId) -> bool
{
    return gBaits.contains(itemId);
}

auto knownFish(const uint16 itemId) -> bool
{
    return gFish.contains(itemId);
}

// A stack past what an in-band cooking recipe still needs. Rods and bait are not fish.
// The bag purge still keeps every fish; this only lets a vendor take the extra.
auto bstFishToVendor(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (PChar == nullptr || PItem == nullptr || PItem->isBusy() || PItem->getBasePrice() == 0)
    {
        return false;
    }
    if (PItem->hasFlag(xi::ItemFlag::NoSale) || PItem->hasFlag(xi::ItemFlag::Rare) || PItem->hasFlag(xi::ItemFlag::Exclusive))
    {
        return false;
    }
    const auto id = PItem->getID();
    if (!knownFish(id) || !bstCook(bot) || id == bot.wantedItem || id == bot.farmItem)
    {
        return false;
    }
    for (uint8 slot = 0; slot < 16; ++slot)
    {
        if (PChar->getEquip(static_cast<SLOTTYPE>(slot)) == PItem)
        {
            return false;
        }
    }
    const auto [main, second] = craftsFor(bot);
    uint32     keep           = 0;
    auto       needOf         = [&](const xi::SkillType craft)
    {
        if (craft != xi::SkillType::Cooking)
        {
            return;
        }
        const auto craftId = static_cast<uint8>(craft);
        const int  level   = levelOf(PChar, craftId);
        for (const auto& recipe : gRecipes)
        {
            if (!inBand(recipe, craftId, level))
            {
                continue;
            }
            uint32 n = 0;
            for (const auto itemId : recipe.ingredient)
            {
                if (itemId == id)
                {
                    ++n;
                }
            }
            if (n > keep)
            {
                keep = n;
            }
        }
    };
    needOf(main);
    needOf(second);
    // A few synths, the same count a supply buy asks for, and never more than one stack.
    keep *= 4;
    if (keep > 12)
    {
        keep = 12;
    }
    const auto have = held(PChar, id);
    const auto qty  = static_cast<uint32>(PItem->getQuantity());
    return have >= qty && have - qty >= keep;
}

// True when this missing stack can be bought, gathered, fished, or taken off a mob in the farm window.
auto matObtainable(CCharEntity* PChar, const uint16 id, const uint32 need) -> bool
{
    if (id == 0 || need == 0 || held(PChar, id) >= need)
    {
        return true;
    }
    if (shopSells(id) || knownFish(id) || gatherSupply(PChar, id).has_value())
    {
        return true;
    }
    return canFarmItem(PChar, id);
}

auto playerCraft(CCharEntity* PChar, const uint16 itemId) -> PlayerCraft
{
    PlayerCraft out;
    if (PChar == nullptr || itemId == 0)
    {
        return out;
    }
    const auto found = gByResult.find(itemId);
    if (found == gByResult.end())
    {
        return out;
    }
    for (const auto* row : found->second)
    {
        if (row->keyItem != 0 && !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(row->keyItem)))
        {
            continue;
        }
        int   cap   = -1;
        uint8 craft = 0;
        for (int i = 0; i < 8; ++i)
        {
            const int here = mainCap(*row, static_cast<uint8>(kCraft0 + i));
            if (here < 0)
            {
                continue;
            }
            cap   = here;
            craft = static_cast<uint8>(kCraft0 + i);
            break;
        }
        if (cap < 0 || levelOf(PChar, craft) < cap)
        {
            continue;
        }
        if (canMake(PChar, *row))
        {
            out.ready          = true;
            out.matsElsewhere  = false;
            out.recipe         = row->id;
            out.gap            = 0;
            return out;
        }

        uint16 ids[8]{};
        uint8  need[8]{};
        uint8  count = 0;
        auto   add   = [&](const uint16 id)
        {
            if (id == 0 || count >= 8)
            {
                return;
            }
            for (uint8 i = 0; i < count; ++i)
            {
                if (ids[i] == id)
                {
                    ++need[i];
                    return;
                }
            }
            ids[count]  = id;
            need[count] = 1;
            ++count;
        };
        add(row->crystal);
        for (const auto id : row->ingredient)
        {
            add(id);
        }
        bool all = true;
        for (uint8 i = 0; i < count; ++i)
        {
            if (!matObtainable(PChar, ids[i], need[i]))
            {
                all = false;
                break;
            }
        }
        const auto gap = gapOf(PChar, *row);
        if (!all || gap == 0 || gap == itemId)
        {
            continue;
        }
        if (!out.matsElsewhere)
        {
            out.matsElsewhere = true;
            out.recipe        = row->id;
            out.gap           = gap;
        }
    }
    return out;
}

auto bstCookReady(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || !bstCook(bot))
    {
        return false;
    }
    const auto craft     = static_cast<uint8>(xi::SkillType::Cooking);
    const int  level     = levelOf(PChar, craft);
    const bool supplyOn  = settingOr<bool>("bots.CRAFT_SUPPLY", false);
    const auto supplyNow = timer::now();
    for (const auto& recipe : gRecipes)
    {
        if (!inBand(recipe, craft, level) || !canMake(PChar, recipe))
        {
            continue;
        }
        // Same skip list pickSynth uses. A rare result already in the bag fails canMake.
        if (supplyOn)
        {
            bool skipped = false;
            for (const auto& row : bot.supply.skip)
            {
                if (row.id == recipe.id && supplyNow < row.until)
                {
                    skipped = true;
                    break;
                }
            }
            if (skipped)
            {
                continue;
            }
        }
        return true;
    }
    return false;
}

auto ownsCraftMaterial(const Bot& bot, const uint16 itemId) -> bool
{
    const auto [main, second] = craftsFor(bot);
    auto       listed         = [&](const xi::SkillType craft) -> bool
    {
        if (craft == xi::SkillType::None)
        {
            return false;
        }
        const int index = static_cast<int>(craft) - static_cast<int>(kCraft0);
        return index >= 0 && index <= 7 && gMats[index].contains(itemId);
    };
    return listed(main) || listed(second);
}

auto soonCraftItem(const xi::SkillType craft, const int level, const uint16 itemId) -> bool
{
    const int index = static_cast<int>(craft) - static_cast<int>(kCraft0);
    if (index < 0 || index > 7 || level < 0 || level > 110 || itemId == 0)
    {
        return false;
    }
    return gSoon.contains(soonPack(index, level, itemId));
}

// The first slots of this id, up to one stack. A later slot is the pile a vendor buys.
auto keepsFirst(CCharEntity* PChar, const CItem* PItem, const uint32 need, const uint32 stack) -> bool
{
    auto* PBag = PChar != nullptr && PItem != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (PBag == nullptr)
    {
        return true;
    }
    uint32 before = 0;
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* row = PBag->GetItem(slot);
        if (row == nullptr || row->getID() != PItem->getID())
        {
            continue;
        }
        if (row == PItem)
        {
            break;
        }
        before += row->getQuantity();
    }
    return sellloot::keepsSlot(before, PItem->getQuantity(), need, std::max<uint32>(1, stack));
}

auto planKeeps(const Bot& bot, CCharEntity* PChar, const CItem* PItem, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || PItem == nullptr)
    {
        return false;
    }
    const auto id   = PItem->getID();
    uint32     need = 0;
    auto       look = [&](const uint32 recipeId)
    {
        const auto found = recipeId != 0 ? gRecipeById.find(recipeId) : gRecipeById.end();
        if (found == gRecipeById.end())
        {
            return;
        }
        uint32 n = found->second->crystal == id ? 1 : 0;
        for (const auto part : found->second->ingredient)
        {
            n += part == id ? 1 : 0;
        }
        need = std::max(need, n);
    };
    for (const auto& plan : bot.craftPlans)
    {
        if (sellloot::planLive(plan, partyLocalMs(tick)))
        {
            look(plan.recipe);
        }
    }
    look(bot.wantRecipe);
    if (bot.supply.source != 0)
    {
        look(bot.supply.recipe);
        look(bot.supply.via);
    }
    return need != 0 && keepsFirst(PChar, PItem, need, PItem->getStackSize());
}

auto keepsCrystalStack(CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (PChar == nullptr || PItem == nullptr)
    {
        return true;
    }
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return true;
    }
    const auto id  = PItem->getID();
    const auto cap = std::max<uint32>(1, PItem->getStackSize());
    uint32     before = 0;
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* row = PBag->GetItem(slot);
        if (row == nullptr || row->getID() != id)
        {
            continue;
        }
        if (row == PItem)
        {
            return before < cap && before + row->getQuantity() <= cap;
        }
        before += row->getQuantity();
    }
    return true;
}

auto wageKeepsCraft(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (PItem == nullptr)
    {
        return false;
    }
    const auto id = PItem->getID();
    const bool loot = sellLootOn();
    if (!gilWageOn() && !loot)
    {
        return ownsCraftMaterial(bot, id);
    }
    const auto [main, second] = craftsFor(bot);
    const auto soon           = [&](const xi::SkillType craft) -> bool
    {
        if (craft == xi::SkillType::None || PChar == nullptr)
        {
            return false;
        }
        return soonCraftItem(craft, levelOf(PChar, static_cast<uint8>(craft)), id);
    };
    if (!soon(main) && !soon(second))
    {
        return false;
    }
    // SELL_LOOT: one stack of any ingredient is what the next synths use. The rest is surplus.
    if (isCrystal(id) || loot)
    {
        return keepsCrystalStack(PChar, PItem);
    }
    return true;
}

void stopFishing(Bot& bot, PacketSystem& packets, const timer::time_point tick, const std::string_view reason)
{
    if (!bot.fishing)
    {
        return;
    }
    endFreeRoute(bot.charId, "fish");
    if (auto* PChar = bot.entity(); PChar != nullptr)
    {
        releaseLine(bot, packets, PChar);
    }
    if (reason != "meet")
    {
        ShowInfoFmt("bots: {} stops fishing: {}", bot.name, reason);
    }
    bot.tripReason.assign(reason);
    dropClaims(bot.charId);
    bot.fishing.reset();
    bot.nextFish = tick + kTradeRest;
}

auto holdsId(CCharEntity* PChar, const uint16 itemId) -> bool
{
    if (held(PChar, itemId) > 0)
    {
        return true;
    }
    const auto* PRod  = PChar != nullptr ? PChar->getEquip(SLOT_RANGED) : nullptr;
    const auto* PBait = PChar != nullptr ? PChar->getEquip(SLOT_AMMO) : nullptr;
    return (PRod != nullptr && PRod->getID() == itemId) || (PBait != nullptr && PBait->getID() == itemId);
}

auto fishingFits(const uint16 id, const uint8 level, const bool rod) -> bool
{
    if (rod ? !gRods.contains(id) : !gBaits.contains(id))
    {
        return false;
    }
    const auto* PWeapon = xi::items::lookup<CItemWeapon>(id);
    return PWeapon != nullptr && PWeapon->getSkillType() == xi::SkillType::Fishing && PWeapon->getReqLvl() <= level;
}

auto zoneFloor(const uint16 zone) -> int
{
    for (const auto& row : craftguide::kZoneFloor)
    {
        if (row.zone == zone)
        {
            return row.floor;
        }
    }
    return 0;
}

auto playerFishingNear(const xi::ZoneId zone, const position_t& pos, const float leeway) -> bool
{
    auto* PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        return false;
    }
    for (const auto id : realPlayerIds(zone))
    {
        const auto* POther = PZone->GetCharByID(id);
        if (POther != nullptr && !POther->inMogHouse() && POther->isFishing() && distance(pos, POther->loc.p) <= leeway)
        {
            return true;
        }
    }
    return false;
}

auto spotForGuide(const Area& area, CCharEntity* PChar) -> std::optional<position_t>
{
    if (area.kind == 0)
    {
        if (area.zone == PChar->getZone())
        {
            return PChar->loc.p;
        }
        return campIn(area.zone, PChar->GetMLevel());
    }
    return edgePoint(area);
}

// 1 started the trip, 2 walked off to buy the guide's bait or rod, 0 fish as today.
auto beginGuideFish(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> int
{
    tickprof::Span                  spot(tickprof::Part::Spot);
    const int                       skill     = fishingutils::GetFishingSkill(PChar);
    const auto                      combat    = PChar->GetMLevel();
    const craftguide::FishStep*     best      = nullptr;
    const Area*                     bestArea  = nullptr;
    position_t                      bestSpot{};
    int                             bestCrowd = kGuideRoom;
    int                             bestIndex = 0;
    int                             index     = 0;
    for (const auto& step : craftguide::kFish)
    {
        ++index;
        if (skill < step.fromLevel || skill > step.toLevel || !gFish.contains(step.fishId) || !gBaits.contains(step.baitId) || !gRods.contains(step.rodId))
        {
            continue;
        }
        if (zoneFloor(step.zone) > static_cast<int>(combat) + 5 || !fishingFits(step.baitId, combat, false))
        {
            continue;
        }
        if (!holdsId(PChar, step.baitId) && !shopSells(step.baitId))
        {
            continue;
        }
        const auto zone = static_cast<xi::ZoneId>(step.zone);
        for (const auto& area : gAreas)
        {
            if (area.zone != zone || !serverWouldUse(area) || wholeZoneInCity(area))
            {
                continue;
            }
            const auto key   = (static_cast<uint32>(step.zone) << 8) | area.areaId;
            const int  crowd = claimCount(kClaimArea, key, bot.charId);
            if (crowd >= kGuideRoom)
            {
                continue;
            }
            std::optional<position_t> spot;
            for (int attempt = 0; attempt < 4 && !spot; ++attempt)
            {
                if (auto candidate = spotForGuide(area, PChar); candidate && !playerFishingNear(area.zone, *candidate, 5.0f))
                {
                    spot = candidate;
                }
            }
            if (!spot)
            {
                continue;
            }
            if (best == nullptr || crowd < bestCrowd || (crowd == bestCrowd && index < bestIndex))
            {
                best      = &step;
                bestArea  = &area;
                bestSpot  = *spot;
                bestCrowd = crowd;
                bestIndex = index;
            }
        }
    }
    if (best == nullptr || bestArea == nullptr)
    {
        return 0;
    }
    if (tackleHeld(PChar, best->baitId) < kBaitStock || !rodHeld(PChar))
    {
        if (settingOr<bool>("bots.SHOPPING", false) && shopForFishing(bot, PChar, best->rodId, best->baitId))
        {
            return 2;
        }
        // S415 R51d (D, UNBLOCK_GRANTS): no shop trip, and no rod or none of the guide's bait: the kit is granted.
        if ((tackleHeld(PChar, best->baitId) == 0 || !rodHeld(PChar)) &&
            !grantFishingKit(bot, PChar, best->rodId, tackleHeld(PChar, best->baitId) == 0 ? best->baitId : 0, "no rod or bait it can buy (guide)"))
        {
            return 0;
        }
        if (tackleHeld(PChar, best->baitId) == 0 || !rodHeld(PChar))
        {
            return 0;
        }
    }

    FishTrip trip;
    trip.zone      = bestArea->zone;
    trip.zoneName  = bestArea->zoneName.empty() ? zoneLabel(bestArea->zone) : bestArea->zoneName;
    trip.area      = bestArea->area;
    trip.spot      = bestSpot;
    trip.guide     = true;
    trip.guideFish = best->fishId;
    trip.guideBait = best->baitId;
    trip.guideRod  = best->rodId;
    trip.guideArea = bestArea->areaId;
    if (bestArea->kind != 0)
    {
        trip.lookAt = true;
        trip.look.x = bestArea->center.x;
        trip.look.y = bestArea->center.y;
        trip.look.z = bestArea->center.z;
    }
    trip.castLimit = xirand::GetRandomNumber<uint8>(10, 21);
    trip.phase     = kFishWalk;
    trip.until     = triptime::tradeWalkUntil(tick); // R51c: tradeWorkUntil on arrival
    if (PChar->getZone() == trip.zone && distance(PChar->loc.p, trip.spot) <= kStandNear)
    {
        trip.phase = kFishPause;
        trip.next  = tick;
    }
    endFreeRoute(bot.charId, "prey");
    endFreeRoute(bot.charId, "roam");
    bot.preySpot.reset();
    bot.preyDrySince = {};
    bot.fishing      = std::move(trip);
    dropClaims(bot.charId);
    takeClaim(bot.charId, kClaimArea, (static_cast<uint32>(best->zone) << 8) | bestArea->areaId);
    ShowInfoFmt("bots: {} fishes {} for {} (guide)", bot.name, bot.fishing->zoneName, itemName(best->fishId));
    return 1;
}

void releaseRod(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar != nullptr)
    {
        releaseLine(bot, packets, PChar);
    }
}

auto startFishing(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const bool asked) -> bool
{
    if (busy(bot, PChar) || bot.gather || bot.fishing || bot.crafting || (!asked && tick < bot.nextFish))
    {
        return false;
    }
    if (freeSlots(PChar) < kFishFree)
    {
        return false;
    }
    // The guide can send the bot to a zone that is not a neighbor. The chance still rolls once.
    // A pilot ask skips that roll. The rod, the bait, and a free bot still have to be there.
    if (settingOr<bool>("bots.FISH_GUIDE", false))
    {
        if (!asked && !settingOr<bool>("bots.ACTIVITIES", false))
        {
            const auto chance = settingOr<uint32>("bots.FISH_CHANCE", 10);
            if (xirand::GetRandomNumber<uint32>(100) >= chance)
            {
                return false;
            }
        }
        if (const int guided = beginGuideFish(bot, PChar, tick); guided != 0)
        {
            return guided == 1;
        }
    }
    const auto water = pickWater(PChar);
    if (!water)
    {
        return false;
    }
    // The hunt-look roll. ACTIVITIES picks the trip itself, so this chance is not a second gate.
    // FISH_GUIDE already rolled it, above, so a declined guide spot is not a second roll.
    if (!asked && !settingOr<bool>("bots.FISH_GUIDE", false) && !settingOr<bool>("bots.ACTIVITIES", false))
    {
        const auto chance = settingOr<uint32>("bots.FISH_CHANCE", 10);
        if (xirand::GetRandomNumber<uint32>(100) >= chance)
        {
            return false;
        }
    }
    if (!rodHeld(PChar) || baitHeld(PChar) < kBaitStock)
    {
        if (settingOr<bool>("bots.SHOPPING", false) && shopForFishing(bot, PChar))
        {
            return false;
        }
        // S415 R51d (D, UNBLOCK_GRANTS): no shop trip: a rod the bot cannot afford, or bait it cannot buy, is granted.
        if ((!rodHeld(PChar) || baitHeld(PChar) == 0) && !bot.shop)
        {
            (void)grantFishingKit(bot, PChar, 0, 0, "no rod or bait it can buy");
        }
        if (!rodHeld(PChar) || baitHeld(PChar) == 0)
        {
            ShowInfoFmt("bots: {} has no usable rod or bait", bot.name);
            bot.nextFish = tick + kTradeRest;
            return false;
        }
    }

    FishTrip trip;
    trip.zone      = water->zone;
    trip.zoneName  = water->zoneName.empty() ? zoneLabel(water->zone) : water->zoneName;
    trip.area      = water->area;
    trip.spot      = water->spot;
    trip.look      = water->look;
    trip.lookAt    = water->lookAt;
    trip.castLimit = xirand::GetRandomNumber<uint8>(10, 21);
    trip.phase     = kFishWalk;
    trip.until     = triptime::tradeWalkUntil(tick); // R51c: tradeWorkUntil on arrival
    if (!water->travel && distance(PChar->loc.p, trip.spot) <= kStandNear)
    {
        trip.phase = kFishPause;
        trip.next  = tick;
    }

    endFreeRoute(bot.charId, "prey");
    endFreeRoute(bot.charId, "roam");
    bot.preySpot.reset();
    bot.preyDrySince = {};
    bot.fishing      = std::move(trip);
    ShowInfoFmt("bots: {} goes fishing at {} ({})", bot.name, bot.fishing->zoneName, bot.fishing->area);
    return true;
}

// Another cast in the same water, far enough from the player that they are not standing on it.
auto shiftCast(const FishTrip& trip, const position_t& avoid) -> std::optional<position_t>
{
    const Area* found = nullptr;
    for (const auto& area : gAreas)
    {
        if (area.zone == trip.zone && area.area == trip.area)
        {
            found = &area;
            break;
        }
    }

    auto clear = [&](const position_t& pos) -> bool
    {
        if (distance(pos, avoid) < 4.0f || distance(pos, trip.spot) < 3.0f)
        {
            return false;
        }
        return found == nullptr || found->kind == 0 || insideArea(*found, pos);
    };

    if (found != nullptr && found->kind == 1)
    {
        const float reach = found->radius < 4 ? 0.0f : static_cast<float>(found->radius) - 3.0f;
        const float base  = std::atan2(trip.spot.z - avoid.z, trip.spot.x - avoid.x);
        for (int step = 0; step < 6; ++step)
        {
            const float angle = base + static_cast<float>(step) * 1.0471976f;
            position_t  pos{};
            pos.x        = found->center.x + std::cos(angle) * reach;
            pos.y        = found->center.y;
            pos.z        = found->center.z + std::sin(angle) * reach;
            pos.rotation = xirand::GetRandomNumber<uint8>(255);
            if (clear(pos))
            {
                return pos;
            }
        }
    }
    else if (found != nullptr && found->kind == 2 && found->bounds.size() >= 3)
    {
        float sx = 0.0f;
        float sz = 0.0f;
        for (const auto& bound : found->bounds)
        {
            sx += bound.x;
            sz += bound.z;
        }
        sx /= static_cast<float>(found->bounds.size());
        sz /= static_cast<float>(found->bounds.size());
        const float base = std::atan2(trip.spot.z - avoid.z, trip.spot.x - avoid.x);
        for (int step = 0; step < 6; ++step)
        {
            const float angle = base + static_cast<float>(step) * 1.0471976f;
            position_t  pos{};
            pos.x        = sx + std::cos(angle) * 6.0f;
            pos.y        = found->center.y;
            pos.z        = sz + std::sin(angle) * 6.0f;
            pos.rotation = xirand::GetRandomNumber<uint8>(255);
            if (insideArea(*found, pos) && clear(pos))
            {
                return pos;
            }
        }
    }

    const auto nearby = spotNear(trip.zone, trip.spot, 4.0f, 12.0f);
    if (nearby.later || !clear(nearby.point))
    {
        return std::nullopt;
    }
    return nearby.point;
}

auto onFishingTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const std::set<uint32>&, const timer::time_point tick) -> bool
{
    if (!bot.fishing)
    {
        return false;
    }
    // Same water or another zone. A cast already in this zone used to take the tick.
    if (meetErrandWaits(bot, "fish"))
    {
        stopFishing(bot, packets, tick, "meet");
        return false;
    }
    if (playerTalking(bot))
    {
        stopFishing(bot, packets, tick, "a player talking");
        return false;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        stopFishing(bot, packets, tick, "attacked");
        return false;
    }
    if (bot.fishing->restockAt != timer::time_point{})
    {
        if (bot.shop)
        {
            return true;
        }
        bot.fishing->until += timer::now() - bot.fishing->restockAt;
        bot.fishing->restockAt = {};
    }
    if (tick >= bot.fishing->until)
    {
        stopFishing(bot, packets, tick, triptime::tradeStopText(bot.fishing->arrived));
        return false;
    }
    if (PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear || PChar->requestedZoneChange)
    {
        return true;
    }
    if (PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return true;
    }

    auto& trip = *bot.fishing;
    if (PChar->getZone() != trip.zone)
    {
        if (PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
        {
            if (moveFreeOn())
            {
                const auto step = routeFree(PChar, trip.zone, trip.spot, "fish", tick, &bot, &packets);
                if (step == RouteMove::Kept)
                {
                    stopFishing(bot, packets, tick, "meet");
                    return false;
                }
                if (step == RouteMove::Failed)
                {
                    stopFishing(bot, packets, tick, "no path");
                    return false;
                }
                if (step != RouteMove::Arrived)
                {
                    return true;
                }
            }
            else
            {
                if (meetErrandWaits(bot, "fish"))
                {
                    stopFishing(bot, packets, tick, "meet");
                    return false;
                }
                travel(PChar, trip.zone, trip.spot, "fish");
                return true;
            }
        }
        else
        {
            return true;
        }
    }

    // A real player on the cast. Reel in first, then another spot in the same water. INTERACTIONS off never looks.
    if (interactionsOn())
    {
        if (const auto* POn = realPlayerAt(trip.zone, trip.spot, 2.0f))
        {
            if (PChar->isFishing())
            {
                releaseLine(bot, packets, PChar);
                return true;
            }
            if (const auto shifted = shiftCast(trip, POn->loc.p))
            {
                trip.spot  = *shifted;
                trip.phase = kFishWalk;
                if (throttle(bot, 0xE1002u, POn->id, std::chrono::minutes(5), tick))
                {
                    ShowInfoFmt("bots: {} yields spot with {}", bot.name, POn->getName());
                    noteInteraction("spot");
                }
            }
        }
    }

    if (trip.phase == kFishWalk || (trip.phase == kFishPause && tick >= trip.next))
    {
        if (distance(PChar->loc.p, trip.spot) > kStandNear)
        {
            walkTo(PChar, trip.spot, kStandNear, tick, "fishing");
            trip.phase = kFishWalk;
            return true;
        }
        // S415 R51c: the first arrival (or a start at the water) ends the walk allowance: 15 minutes from here.
        if (!trip.arrived)
        {
            trip.arrived = true;
            trip.until   = triptime::tradeWorkUntil(tick);
        }
        if (trip.guide && playerFishingNear(trip.zone, trip.spot, 5.0f))
        {
            if (trip.guideNudges >= 4)
            {
                stopFishing(bot, packets, tick, "a player fishing");
                return false;
            }
            const float angle = static_cast<float>(trip.guideNudges) * 1.5707963f;
            trip.spot.x += std::cos(angle) * 8.0f;
            trip.spot.z += std::sin(angle) * 8.0f;
            ++trip.guideNudges;
            trip.phase = kFishWalk;
            return true;
        }
        PChar->PAI->PathFind->Clear();
        if (trip.lookAt)
        {
            PChar->PAI->PathFind->LookAt(trip.look);
        }
        return beginCast(bot, packets, PChar, tick);
    }

    if (tick < trip.next)
    {
        return true;
    }

    if (trip.phase == kFishBite)
    {
        sendFish(bot, packets, PChar, GP_CLI_COMMAND_FISHING_2_MODE::RequestCheckHook, 0, 0);
        if (fishDebug())
        {
            const auto* PFish = PChar->hookedFish;
            ShowInfoFmt("bots: fishdbg {} hook anim {} fish {} hooked {} catch {} type {} level {} limit {}", bot.name, static_cast<int>(PChar->animation),
                        PFish != nullptr, PFish != nullptr && PFish->hooked, PFish != nullptr ? PFish->catchid : 0, PFish != nullptr ? static_cast<int>(PFish->catchtype) : -1,
                        PFish != nullptr ? PFish->catchlevel : 0, PFish != nullptr ? PFish->timelimit : 0);
        }
        if (PChar->animation == xi::Animation::NewFishingFish && PChar->hookedFish != nullptr && PChar->hookedFish->hooked)
        {
            const int wait = reelFor(PChar, PChar->hookedFish, trip.reelPara, trip.reelPara2);
            trip.phase     = kFishFight;
            trip.next      = tick + std::chrono::seconds(wait);
            return true;
        }
        if (PChar->isFishing())
        {
            sendFish(bot, packets, PChar, GP_CLI_COMMAND_FISHING_2_MODE::RequestRelease, 0, 0);
        }
        trip.phase = kFishPause;
        trip.next  = tick + std::chrono::seconds(xirand::GetRandomNumber(6, 10));
        return true;
    }

    if (trip.phase == kFishFight)
    {
        sendFish(bot, packets, PChar, GP_CLI_COMMAND_FISHING_2_MODE::RequestEndMiniGame, trip.reelPara, trip.reelPara2);
        if (fishDebug())
        {
            const auto* PFish = PChar->hookedFish;
            ShowInfoFmt("bots: fishdbg {} reel para {} para2 {} anim {} success {}", bot.name, trip.reelPara, trip.reelPara2, static_cast<int>(PChar->animation),
                        PFish != nullptr ? static_cast<int>(PFish->successtype) : -1);
        }
        if ((PChar->hookedFish != nullptr && PChar->hookedFish->successtype == FISHINGSUCCESSTYPE_RODBREAK) ||
            PChar->animation == xi::Animation::NewFishingRodBreak)
        {
            trip.broke = true;
        }
        else
        {
            noteCatch(bot, PChar);
        }
        if (PChar->isFishing())
        {
            sendFish(bot, packets, PChar, GP_CLI_COMMAND_FISHING_2_MODE::RequestRelease, 0, 0);
        }
        if (trip.broke)
        {
            // Buy the same rod, or the cheapest this purse can cover. The trip stays; the vendor walk pauses the clock.
            if (restockTackle(bot, packets, PChar))
            {
                ShowInfoFmt("bots: {} replaces a broken rod", bot.name);
                trip.broke = false;
                // Still kFishFight, the next tick would send EndMiniGame with the old reel.
                trip.phase = kFishWalk;
                return true;
            }
            stopFishing(bot, packets, tick, "rod broken");
            return false;
        }
        if (freeSlots(PChar) < kFishFree)
        {
            stopFishing(bot, packets, tick, "fewer than 3 free slots");
            return false;
        }
        if (baitHeld(PChar) < kBaitLow || !rodHeld(PChar))
        {
            if (restockTackle(bot, packets, PChar))
            {
                return true;
            }
            if (baitHeld(PChar) == 0)
            {
                stopFishing(bot, packets, tick, "no bait");
                return false;
            }
            if (!rodHeld(PChar))
            {
                stopFishing(bot, packets, tick, "rod broken");
                return false;
            }
        }
        trip.phase = kFishPause;
        trip.next  = tick + std::chrono::seconds(xirand::GetRandomNumber(6, 10));
    }
    return true;
}

void stopCrafting(Bot& bot, const timer::time_point tick, const std::string_view reason)
{
    if (!bot.crafting)
    {
        return;
    }
    endFreeRoute(bot.charId, "craft");
    if (auto* PChar = bot.entity(); PChar != nullptr)
    {
        finishSynth(bot, PChar, tick);
    }
    if (reason != "meet")
    {
        ShowInfoFmt("bots: {} stops crafting: {}", bot.name, reason);
    }
    bot.tripReason.assign(reason);
    if (playerItemsOn())
    {
        bot.wantRecipe = 0;
    }
    dropClaims(bot.charId);
    bot.crafting.reset();
    bot.nextCraft = tick + kTradeRest;
}

// Enough of one in-band recipe for a few synths. False when something in band can already be made, or nothing is short an item.
auto craftToBuy(const Bot& bot, CCharEntity* PChar, std::vector<ShopBuy>& wants) -> bool
{
    wants.clear();
    const auto [main, second] = craftsFor(bot);
    const Recipe* best        = nullptr;
    uint32        bestCost    = 0xFFFFFFFFu;
    int           bestCap     = -1;
    int           bestRank    = -1;
    bool          bestMain    = false;
    bool          bestCrystal = false;
    bool          bestFish    = false;
    bool          anyReady    = false;

    auto scan = [&](const xi::SkillType craft, const bool isMain)
    {
        if (craft == xi::SkillType::None || anyReady)
        {
            return;
        }
        const auto craftId   = static_cast<uint8>(craft);
        const int  level     = levelOf(PChar, craftId);
        const bool cook      = craft == xi::SkillType::Cooking && bstCook(bot);
        const int  fishSkill = cook ? fishingutils::GetFishingSkill(PChar) : 0;
        for (const auto& recipe : gRecipes)
        {
            if (!inBand(recipe, craftId, level))
            {
                continue;
            }
            if (canMake(PChar, recipe))
            {
                anyReady = true;
                return;
            }
            if (cook && !cookSupplied(PChar, recipe, fishSkill))
            {
                continue;
            }

            uint16 ids[9]{};
            uint8  need[9]{};
            uint8  count = 0;
            auto   add   = [&](const uint16 itemId)
            {
                if (itemId == 0 || count >= 9)
                {
                    return;
                }
                for (uint8 i = 0; i < count; ++i)
                {
                    if (ids[i] == itemId)
                    {
                        ++need[i];
                        return;
                    }
                }
                ids[count]  = itemId;
                need[count] = 1;
                ++count;
            };
            add(recipe.crystal);
            for (const auto itemId : recipe.ingredient)
            {
                add(itemId);
            }

            uint32 sum       = 0;
            bool   shortItem = false;
            bool   buyable   = true;
            for (uint8 i = 0; i < count; ++i)
            {
                if (held(PChar, ids[i]) >= need[i])
                {
                    continue;
                }
                shortItem = true;
                // Cooking: a crystal is never on a shelf, and a fish the shop does not sell is caught.
                if (cook && (isCrystal(ids[i]) || (knownFish(ids[i]) && !shopSells(ids[i]))))
                {
                    continue;
                }
                if (cook && !shopSells(ids[i]))
                {
                    buyable = false;
                }
                const auto cost = priceOf(ids[i]);
                sum             = sum > 0xFFFFFFFFu - cost ? 0xFFFFFFFFu : sum + cost;
            }
            if (!shortItem || (cook && !buyable))
            {
                continue;
            }
            const int cap  = mainCap(recipe, craftId);
            const int rank = cook ? cookRank(recipe, fishSkill) : 0;
            const bool crystalNow = cook && held(PChar, recipe.crystal) > 0;
            const bool fishNow    = cook && cookWaitingOnFish(PChar, recipe, fishSkill);
            const bool ranked     = rank > bestRank || (rank == bestRank && (cap > bestCap ||
                                                          (cap == bestCap && (sum < bestCost || (sum == bestCost && isMain && !bestMain)))));
            // A crystal already in the bag, then a recipe the vendors cover, then pet food and skill-up.
            // Other crafts still buy the cheapest.
            const bool better = cook
                                    ? best == nullptr || (crystalNow && !bestCrystal) ||
                                          (crystalNow == bestCrystal && ((!fishNow && bestFish) || (fishNow == bestFish && ranked)))
                                    : best == nullptr || sum < bestCost || (sum == bestCost && (cap > bestCap || (cap == bestCap && isMain && !bestMain)));
            if (better)
            {
                best        = &recipe;
                bestCost    = sum;
                bestCap     = cap;
                bestRank    = rank;
                bestMain    = isMain;
                bestCrystal = crystalNow;
                bestFish    = fishNow;
            }
        }
    };

    scan(main, true);
    if (!anyReady)
    {
        scan(second, false);
    }
    if (anyReady || best == nullptr)
    {
        return false;
    }

    uint16 ids[9]{};
    uint8  need[9]{};
    uint8  count = 0;
    auto   add   = [&](const uint16 itemId)
    {
        if (itemId == 0 || count >= 9)
        {
            return;
        }
        for (uint8 i = 0; i < count; ++i)
        {
            if (ids[i] == itemId)
            {
                ++need[i];
                return;
            }
        }
        ids[count]  = itemId;
        need[count] = 1;
        ++count;
    };
    add(best->crystal);
    for (const auto itemId : best->ingredient)
    {
        add(itemId);
    }
    for (uint8 i = 0; i < count; ++i)
    {
        const auto have = held(PChar, ids[i]);
        const auto want = static_cast<uint32>(need[i]) * 4;
        if (have >= want)
        {
            continue;
        }
        // Cooking: the crystal is a drop, and a fish is caught. Neither is a reason to skip the rest of the list.
        if (bstCook(bot) && !shopSells(ids[i]) && (isCrystal(ids[i]) || knownFish(ids[i])))
        {
            continue;
        }
        wants.push_back(ShopBuy{ ids[i], static_cast<uint16>(std::min<uint32>(want - have, 99)) });
    }
    return !wants.empty();
}

auto startCrafting(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const bool asked) -> bool
{
    if (busy(bot, PChar) || bot.gather || bot.fishing || bot.crafting || (!asked && tick < bot.nextCraft))
    {
        return false;
    }
    // Same as fishing: the picker is the only caller while ACTIVITIES is on.
    // A pilot ask skips the roll. The synth it can attempt is still required.
    if (!asked && !settingOr<bool>("bots.ACTIVITIES", false))
    {
        const auto chance = settingOr<uint32>("bots.CRAFT_CHANCE", 10);
        if (xirand::GetRandomNumber<uint32>(100) >= chance)
        {
            return false;
        }
    }

    const auto [main, second] = craftsFor(bot);
    auto picked               = pickSynth(PChar, main, second, bot);
    ++gCraftHour.picks;
    // S415 R51d (C, UNBLOCK_GRANTS): a material planSupply finds no source for is granted, and the pick runs once more.
    // S415 R51e: planned, sized and un-skipped by the gap's own recipe (gapRecipe), not the pick's (empty in the generic
    // branch, so a 2-unit gap was granted 1 at a time, 30 min apart).
    if (!picked.ok && picked.missing != 0 && settingOr<bool>("bots.CRAFT_SUPPLY", false) && unblockGrantsOn())
    {
        rememberGap(bot, PChar, picked.missing, gapRecipe(picked));
        if (grantSupplyGap(bot, PChar, picked.missing, gapRecipe(picked), tick))
        {
            picked = pickSynth(PChar, main, second, bot);
        }
        else
        {
            // No grant (a source was found, or the 30-min grant gap): the gap is remembered, as the branch below does.
            bot.nextCraft = bot.supply.source == kSupplyCraft ? tick : tick + kTradeRest;
            return false;
        }
    }
    if (!picked.ok)
    {
        if (settingOr<bool>("bots.CRAFT_SUPPLY", false))
        {
            if (picked.missing != 0)
            {
                rememberGap(bot, PChar, picked.missing, picked.recipe.id != 0 ? &picked.recipe : nullptr);
            }
            else
            {
                ShowInfoFmt("bots: {} has nothing to craft in the skill band", bot.name);
            }
            bot.nextCraft = bot.supply.source == kSupplyCraft ? tick : tick + kTradeRest;
            return false;
        }
        if (picked.guideBuy)
        {
            std::vector<ShopBuy> wants;
            const auto           have = held(PChar, picked.missing);
            if (picked.missing != 0 && have < 4)
            {
                wants.push_back(ShopBuy{ picked.missing, static_cast<uint16>(std::min<uint32>(4 - have, 99)) });
            }
            uint16 unsold = 0;
            if (!wants.empty() && settingOr<bool>("bots.SHOPPING", false) && shopForSupplies(bot, PChar, wants, unsold))
            {
                if (unsold != 0)
                {
                    rememberGap(bot, PChar, unsold, &picked.recipe);
                }
                return false;
            }
            rememberGap(bot, PChar, picked.missing, &picked.recipe);
            bot.nextCraft = tick + kTradeRest;
            return false;
        }
        if (settingOr<bool>("bots.SHOPPING", false))
        {
            std::vector<ShopBuy> wants;
            uint16               unsold = 0;
            if (craftToBuy(bot, PChar, wants) && shopForSupplies(bot, PChar, wants, unsold))
            {
                if (unsold != 0)
                {
                    rememberGap(bot, PChar, unsold, &picked.recipe);
                }
                return false;
            }
        }
        if (picked.missing != 0)
        {
            rememberGap(bot, PChar, picked.missing, picked.recipe.id != 0 ? &picked.recipe : nullptr);
        }
        else
        {
            ShowInfoFmt("bots: {} has nothing to craft in the skill band", bot.name);
        }
        bot.nextCraft = tick + kTradeRest;
        return false;
    }
    if (freeSlots(PChar) < 1)
    {
        ShowInfoFmt("bots: {} cannot craft: inventory full", bot.name);
        bot.nextCraft = tick + kTradeRest;
        return false;
    }

    const auto* PGuild = guildFor(static_cast<xi::SkillType>(picked.craft), PChar->profile.nation);
    CraftTrip   trip;
    trip.craft = picked.craft;
    trip.limit = xirand::GetRandomNumber<uint8>(5, 13);
    trip.until = triptime::tradeWalkUntil(tick); // R51c: tradeWorkUntil on arrival
    trip.phase = kCraftWalk;
    if (PGuild != nullptr)
    {
        trip.zone     = PGuild->zone;
        trip.anchor.x = PGuild->x;
        trip.anchor.y = PGuild->y;
        trip.anchor.z = PGuild->z;
    }
    else if ((static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0)
    {
        trip.zone   = PChar->getZone();
        trip.anchor = PChar->loc.p;
        trip.spot   = PChar->loc.p;
        trip.placed = true;
    }
    else
    {
        ShowInfoFmt("bots: {} has no guild zone for {}", bot.name, craftName(picked.craft));
        bot.nextCraft = tick + kTradeRest;
        return false;
    }

    if (PChar->getZone() == trip.zone)
    {
        trip.spot   = spotNear(trip.zone, trip.anchor, 1.5f, 3.5f, true).point;
        trip.placed = true;
        if (const auto ring = ringAround(PChar, trip.anchor))
        {
            trip.spot = *ring;
        }
        else
        {
            trip.placed = false;
        }
    }

    bot.wantedItem = 0;
    endFreeRoute(bot.charId, "prey");
    endFreeRoute(bot.charId, "roam");
    bot.preySpot.reset();
    bot.preyDrySince = {};
    bot.crafting     = std::move(trip);
    if (settingOr<bool>("bots.CRAFT_GUIDE", false))
    {
        dropClaims(bot.charId);
        takeClaim(bot.charId, kClaimGuild, guildKey(static_cast<xi::SkillType>(picked.craft), PChar->profile.nation));
        if (picked.recipe.id != 0)
        {
            takeClaim(bot.charId, kClaimRecipe, picked.recipe.id);
        }
    }
    const char* where = PGuild != nullptr ? PGuild->where : nullptr;
    if (auto* PZone = zoneutils::GetZone(bot.crafting->zone); PZone != nullptr)
    {
        ShowInfoFmt("bots: {} goes crafting ({}) in {}", bot.name, craftName(picked.craft), prettyName(PZone->getName()));
    }
    else
    {
        ShowInfoFmt("bots: {} goes crafting ({}) in {}", bot.name, craftName(picked.craft), where != nullptr ? where : "a town");
    }
    ++gCraftHour.started;
    return true;
}

auto onCraftingTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const std::set<uint32>&, const timer::time_point tick) -> bool
{
    if (!bot.crafting)
    {
        return false;
    }
    // Same guild or another zone. Standing at the bench used to take the tick.
    if (meetErrandWaits(bot, "craft"))
    {
        stopCrafting(bot, tick, "meet");
        return false;
    }
    if (playerTalking(bot))
    {
        stopCrafting(bot, tick, "a player talking");
        return false;
    }
    if (tick >= bot.crafting->until)
    {
        stopCrafting(bot, tick, triptime::tradeStopText(bot.crafting->arrived));
        return false;
    }
    if (PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear || PChar->requestedZoneChange)
    {
        return true;
    }
    if (PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return true;
    }

    auto& trip = *bot.crafting;
    if (PChar->getZone() != trip.zone)
    {
        if (PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
        {
            const auto at = trip.placed ? trip.spot : trip.anchor;
            if (moveFreeOn())
            {
                const auto step = routeFree(PChar, trip.zone, at, "craft", tick, &bot, &packets);
                if (step == RouteMove::Kept)
                {
                    stopCrafting(bot, tick, "meet");
                    return false;
                }
                if (step == RouteMove::Failed)
                {
                    stopCrafting(bot, tick, "no path");
                    return false;
                }
                if (step != RouteMove::Arrived)
                {
                    return true;
                }
            }
            else
            {
                if (meetErrandWaits(bot, "craft"))
                {
                    stopCrafting(bot, tick, "meet");
                    return false;
                }
                travel(PChar, trip.zone, at, "craft");
                return true;
            }
        }
        else
        {
            return true;
        }
    }
    if (!trip.placed)
    {
        trip.spot = spotNear(trip.zone, trip.anchor, 1.5f, 3.5f, true).point;
        if (const auto ring = ringAround(PChar, trip.anchor))
        {
            trip.spot = *ring;
        }
        else
        {
            return true;
        }
        trip.placed = true;
    }
    if (distance(PChar->loc.p, trip.spot) > kStandNear)
    {
        walkTo(PChar, trip.spot, kStandNear, tick, "a guild", &bot, &packets);
        return true;
    }
    // S415 R51c: the first arrival at the stand point ends the walk allowance: 15 minutes from here.
    if (!trip.arrived)
    {
        trip.arrived = true;
        trip.until   = triptime::tradeWorkUntil(tick);
    }
    PChar->PAI->PathFind->Clear();
    PChar->PAI->PathFind->LookAt(trip.anchor);

    if (trip.phase == kCraftWork)
    {
        if (PChar->animation == xi::Animation::Synth)
        {
            return true;
        }
        finishSynth(bot, PChar, tick);
        if (!bot.crafting)
        {
            return false;
        }
        if (trip.done >= trip.limit)
        {
            stopCrafting(bot, tick, fmt::format("{} synths", trip.done));
            return false;
        }
    }
    if (trip.phase == kCraftPause && tick < trip.next)
    {
        return true;
    }
    if (PChar->m_LastSynthTime + std::chrono::seconds(15) > timer::now())
    {
        trip.phase = kCraftPause;
        trip.next  = PChar->m_LastSynthTime + std::chrono::seconds(16);
        return true;
    }
    if (PChar->UContainer != nullptr && PChar->UContainer->GetType() != UCONTAINER_EMPTY)
    {
        return true;
    }
    if (freeSlots(PChar) < 1)
    {
        stopCrafting(bot, tick, "inventory full");
        return false;
    }

    // Stay on the craft this trip started. A second craft is only a reason to have started.
    const auto picked = pickSynth(PChar, static_cast<xi::SkillType>(trip.craft), xi::SkillType::None, bot);
    if (!picked.ok)
    {
        rememberGap(bot, PChar, picked.missing, picked.recipe.id != 0 ? &picked.recipe : nullptr);
        stopCrafting(bot, tick, "no materials");
        if (settingOr<bool>("bots.CRAFT_SUPPLY", false) && bot.supply.source == kSupplyCraft)
        {
            bot.nextCraft = tick;
        }
        return false;
    }

    uint8 crystalSlot = 0;
    uint8 itemSlots[8]{};
    uint8 itemCount = 0;
    if (!assignSlots(PChar, picked.recipe, crystalSlot, itemSlots, itemCount))
    {
        rememberGap(bot, PChar, gapOf(PChar, picked.recipe), &picked.recipe);
        stopCrafting(bot, tick, "no materials");
        if (settingOr<bool>("bots.CRAFT_SUPPLY", false) && bot.supply.source == kSupplyCraft)
        {
            bot.nextCraft = tick;
        }
        return false;
    }

    standUp(bot, packets, PChar);
    if (PChar->animation != xi::Animation::None)
    {
        return true;
    }
    trip.skillBefore = PChar->RealSkills.skill[trip.craft];
    sendSynth(bot, packets, PChar, picked.recipe, crystalSlot, itemSlots, itemCount);
    if (PChar->animation != xi::Animation::Synth)
    {
        stopCrafting(bot, tick, "cannot synthesize");
        return false;
    }
    if (picked.guide)
    {
        ShowInfoFmt("bots: {} crafts {} (guide {} {}-{})", bot.name, itemName(picked.recipe.result), craftName(picked.craft),
                    static_cast<int>(picked.guideFrom), static_cast<int>(picked.guideTo));
    }
    if (settingOr<bool>("bots.CRAFT_GUIDE", false))
    {
        dropClaims(bot.charId);
        takeClaim(bot.charId, kClaimGuild, guildKey(static_cast<xi::SkillType>(picked.craft), PChar->profile.nation));
        if (picked.recipe.id != 0)
        {
            takeClaim(bot.charId, kClaimRecipe, picked.recipe.id);
        }
    }
    trip.phase = kCraftWork;
    return true;
}

auto pilotCraftName(const Bot& bot) -> const char*
{
    const auto [main, second] = craftsFor(bot);
    (void)second;
    return craftName(static_cast<uint8>(main));
}

auto craftMakesNamed(const std::string_view phrase) -> std::vector<CraftMake>
{
    return craftMakesNamedHere(phrase);
}

auto crafterBeginSynth(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 recipeId) -> bool
{
    return beginSynthById(bot, packets, PChar, recipeId);
}

} // namespace bots
