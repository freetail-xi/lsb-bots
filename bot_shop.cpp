//
// Buying supplies and selling loot at NPC shops.
//
//   The bot walks up and sends the same packets a client does: talk, then shop buy
//   (0x083) or guild buy (0x0AA), or sell appraise (0x084) and sell confirm (0x085).
//   Nothing is added or removed except by those handlers. Which NPC stocks an item
//   is the generated table (tools/build_shops.py), indexed once at startup.
//

#include "bots.h"
#include "bot_sleep_fix.h"
#include "bot_healer_goal.h"
#include "bot_spell_fund.h"
#include "bot_quest_items_data.h"

#include "bot_meet.h"
#include "bot_route.h"
#include "bot_wage.h"
#include "bot_trip_time.h"
#include "bot_unblock.h"
#include "bot_food.h"
#include "bot_bazaar_stuck.h"
#include "bot_npc_reach.h"
#include "bot_idle_party.h"
#include "bot_shops_data.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/utils.h"
#include "common/vana_time.h"
#include "common/xirand.h"

#include "data/enums/item_flag.h"
#include "data/enums/key_item.h"
#include "data/enums/skill_type.h"

#include "map/ai/ai_container.h"
#include "map/conquest_system.h"
#include "map/ai/helpers/pathfind.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/enums/chat_message_type.h"
#include "map/items.h"
#include "map/items/item.h"
#include "map/items/item_weapon.h"
#include "map/items/transactions/item_claim.h"
#include "map/status_effect_container.h"
#include "map/spell.h"
#include "map/packet_system.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/entity_update.h"
#include "map/packets/c2s/0x05b_eventend.h"
#include "map/packets/s2c/0x052_eventucoff.h"
#include "map/packets/c2s/0x083_shop_buy.h"
#include "map/packets/c2s/0x084_shop_sell_req.h"
#include "map/packets/c2s/0x085_shop_sell_set.h"
#include "map/packets/c2s/0x0aa_guild_buy.h"
#include "map/packets/c2s/0x0de_inspect_message.h"
#include "map/packets/c2s/0x109_bazaar_open.h"
#include "map/packets/c2s/0x10a_bazaar_itemset.h"
#include "map/packets/c2s/0x10b_bazaar_close.h"
#include "map/trade_container.h"
#include "map/utils/charutils.h"
#include "map/utils/itemutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bots
{

namespace
{

constexpr float  kShopNear   = 5.5f; // talk is accepted out to 6
constexpr int    kBagRoom    = 5;    // Z1 calls the bag nearly full under this many free slots
constexpr int    kSellSlots  = 3;    // a vendor trip has to free at least this many slots
constexpr auto   kSellWait   = std::chrono::minutes(30); // otherwise, don't look again until this
constexpr auto   kSellRescan = std::chrono::seconds(5);  // inside that wait, an unchanged bag is re-scanned this often
constexpr auto   kShopCap    = std::chrono::minutes(20);
constexpr uint16 kWillowRod  = 17391;
constexpr uint16 kLugworm    = 17395;
constexpr uint32 kOldReserve = 1000; // SHOP_GIL_RESERVE before SMALL_PURSE. A purse under this may be spent whole
constexpr uint16 kScrollBase = 4608; // spell id + this is the scroll. Cure is 1, so the scroll is 4609
constexpr uint16 kBronzeCap  = 12448;
constexpr uint16 kBronzeBody = 12576; // bronze harness
constexpr uint16 kBronzeFeet = 12992; // solea
constexpr auto   kWageSlot = 30u; // seconds. A bot starts a wage trip only in its own second of this window. One ready answer lives this long.

std::unordered_set<uint32> gWageSellers;

struct Shelf
{
    uint16 vendor{};
    uint16 offer{};
};

std::unordered_map<uint16, std::vector<Shelf>> gByItem;

auto shoppingOn() -> bool
{
    return settingOr<bool>("bots.SHOPPING", false);
}

auto gilOf(CCharEntity* PChar) -> uint32
{
    auto* PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    const auto* PGil = PBag != nullptr ? PBag->GetItem(0) : nullptr;
    return PGil != nullptr ? PGil->getQuantity() : 0;
}

auto budgetOf(CCharEntity* PChar) -> uint32
{
    const auto gil     = gilOf(PChar);
    const auto share   = settingOr<uint32>("bots.SHOP_GIL_SHARE", 30);
    // SMALL_PURSE forces the reserve to 0. The floor is not this reserve: the early buy leaves it.
    // It is not added back here. shopForFishing raises a bait buy up to the floor. A craft restock keeps the share.
    const auto reserve = smallPurseOn() ? 0u : settingOr<uint32>("bots.SHOP_GIL_RESERVE", 1000);
    if (gil <= reserve)
    {
        return 0;
    }
    const auto slice = static_cast<uint32>((static_cast<uint64>(gil) * std::min<uint32>(share, 100)) / 100);
    return std::min(slice, gil - reserve);
}

// Gil above SHOP_GIL_FLOOR. The core-scroll fund stops on this, and the buy spends the same figure.
auto gilAboveFloor(CCharEntity* PChar) -> uint32
{
    const auto held  = gilOf(PChar);
    const auto floor = shopGilFloor();
    return held > floor ? held - floor : 0u;
}

// What the early buy may spend. Under the old reserve, the share does not apply: the purse above the floor.
// At or above that reserve, the usual share (and a reserve of 0) is the cap.
auto earlySpend(CCharEntity* PChar) -> uint32
{
    const auto gil   = gilOf(PChar);
    const auto floor = shopGilFloor();
    if (gil <= floor)
    {
        return 0;
    }
    if (gil < kOldReserve)
    {
        return gil - floor;
    }
    return budgetOf(PChar);
}

// Vendor prices are compared with this. Off, or a purse at the old reserve or above: the gil they are holding.
// Under that reserve with the small purse on: gil above the floor, so the early buy cannot take the bait money.
auto spendCap(CCharEntity* PChar) -> uint32
{
    const auto gil = gilOf(PChar);
    if (smallPurseOn() && gil < kOldReserve)
    {
        return earlySpend(PChar);
    }
    return gil;
}

auto itemLabel(const uint16 id) -> std::string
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

auto openNow(const shops::Vendor& vendor) -> bool
{
    if (vendor.guild == 0)
    {
        return true;
    }
    const auto now  = vanadiel_time::now();
    const auto hour = vanadiel_time::get_hour(now);
    const auto day  = vanadiel_time::get_weekday(now);
    if (vendor.holiday != 255 && day == vendor.holiday)
    {
        return false;
    }
    return hour >= vendor.openHour && hour < vendor.closeHour;
}

auto rankOk(CCharEntity* PChar, const shops::Offer& offer) -> bool
{
    if (offer.skill == 0)
    {
        return true;
    }
    return PChar->RealSkills.rank[offer.skill] >= offer.rank;
}

// A Wings of the Goddess counter is not a free-time shop. Pool bots have no [S] errand.
// Abyssea (Silver_Owl in zone 15) is after the era: no bot goes there either.
auto pastShop(const uint16 zone) -> bool
{
    return pastZone(static_cast<xi::ZoneId>(zone)) || afterEra(zone);
}

// San d'Oria, Bastok, or Windurst, matching the character's nation. Jeuno is not a home city.
auto homeVendor(const CCharEntity* PChar, const shops::Vendor& vendor) -> bool
{
    const auto nation = static_cast<uint8>(PChar->profile.nation);
    return (nation == 0 && vendor.zone >= 230 && vendor.zone <= 233) ||
           (nation == 1 && vendor.zone >= 234 && vendor.zone <= 237) ||
           (nation == 2 && vendor.zone >= 238 && vendor.zone <= 242);
}

// 0 this zone, 1 the home nation, 2 anywhere else. A cheap local weapon beats a slightly stronger one abroad.
auto vendorTier(const CCharEntity* PChar, const shops::Vendor& vendor) -> int
{
    if (static_cast<uint16>(PChar->getZone()) == vendor.zone)
    {
        return 0;
    }
    return homeVendor(PChar, vendor) ? 1 : 2;
}

// Same zone first, then this nation, then a zone this process actually runs.
auto vendorScore(CCharEntity* PChar, const shops::Vendor& vendor) -> int
{
    if (static_cast<uint16>(PChar->getZone()) == vendor.zone)
    {
        position_t pos{};
        pos.x = vendor.x;
        pos.y = vendor.y;
        pos.z = vendor.z;
        return static_cast<int>(distance(PChar->loc.p, pos));
    }
    int score = 100000;
    if (!zoneLocal(static_cast<xi::ZoneId>(vendor.zone)))
    {
        score += 100000;
    }
    if (homeVendor(PChar, vendor))
    {
        score -= 20000;
    }
    return score;
}

// Regine's shop opens from event 510's option, not from the talk. A sell cannot appraise there.
auto menuVendor(const shops::Vendor& vendor) -> bool
{
    return vendor.name != nullptr && std::strcmp(vendor.name, "Regine") == 0;
}

// The route would not finish this walk: another process's zone, a missing pass, the hop cap, or no on-foot path.
// Regine's turn-in cutscene (csid 603) completes Flyers for Regine on any option, so that bot does not go.
auto regineQuestTurnin(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    // quest log SANDORIA is 0, FLYERS_FOR_REGINE is 16, QUEST_ACCEPTED is 1. The mask is the script's [ffr]deliveryMask.
    if (charutils::getQuestStatus(PChar, 0, 16) != 1)
    {
        return false;
    }
    const auto mask = charutils::GetCharVar(PChar, "[ffr]deliveryMask");
    return (static_cast<uint32>(mask) & 0x7FFFu) == 0x7FFFu;
}

// NPC_REACH_FIX: a vendor in a room no walk gets into.
auto vendorCutOff(const shops::Vendor& vendor) -> bool
{
    return npcReachFixOn() && vendor.name != nullptr && npcreach::vendorCutOff(vendor.zone, vendor.name);
}

auto vendorUnreached(CCharEntity* PChar, const shops::Vendor& vendor) -> bool
{
    if (PChar == nullptr)
    {
        return true;
    }
    if (menuVendor(vendor) && regineQuestTurnin(PChar))
    {
        return true;
    }
    if (vendorCutOff(vendor))
    {
        return true;
    }
    return routeShopBlocked(PChar->getZone(), static_cast<xi::ZoneId>(vendor.zone), PChar);
}

// Event 510 option 0 is her white page, option 1 the black page. Stone and the elementals are the black page.
auto regineOption(const ShopTrip& trip) -> uint32
{
    for (uint8 i = 0; i < trip.count; ++i)
    {
        if (trip.line[i].item >= 4700)
        {
            return 1;
        }
    }
    return 0;
}

// Banish is conquest place 2: on the shelf only while that nation is not in third.
// The generated table keeps place 3, which is always stocked. Cure, Dia, and Stone are place 3.
constexpr uint16       kBanishScroll = 4636;
constexpr shops::Offer kBanishOffer{ kBanishScroll, 156, 0, 0 };

// Same bits as luautils::GetNationRank. 0 Sandoria, 1 Bastok, 2 Windurst.
auto nationRank(const uint8 nation) -> uint8
{
    const uint8 balance  = conquest::GetBalance();
    const uint8 sandoria = balance & 0x3U;
    const uint8 bastok   = (balance >> 2U) & 0x3U;
    const uint8 windurst = (balance >> 4U) & 0x3U;
    uint8       rank     = 0;
    if (nation == 0)
    {
        rank = sandoria;
    }
    else if (nation == 1)
    {
        rank = bastok;
    }
    else if (nation == 2)
    {
        rank = windurst;
    }
    else
    {
        return 0;
    }
    // A two-way tie for first is read as second. A three-way tie is read as third.
    if (rank == 1)
    {
        rank = static_cast<uint8>((sandoria == 1) + (bastok == 1) + (windurst == 1));
    }
    return rank;
}

auto vendorNation(const uint16 zone) -> uint8
{
    if (zone >= 230 && zone <= 233)
    {
        return 0;
    }
    if (zone >= 234 && zone <= 237)
    {
        return 1;
    }
    if (zone >= 238 && zone <= 242)
    {
        return 2;
    }
    return 255;
}

auto fameOf(const CCharEntity* PChar, const uint8 nation) -> uint16
{
    if (PChar == nullptr)
    {
        return 0;
    }
    if (nation == 0)
    {
        return PChar->profile.fame.Sandoria;
    }
    if (nation == 1)
    {
        return PChar->profile.fame.Bastok;
    }
    if (nation == 2)
    {
        return PChar->profile.fame.Windurst;
    }
    return 0;
}

// xi.shop.nation, and xi.shop.general opened with a nation fame area. Plain general and generalGuild charge the list.
// File names, sorted for bsearch. Regine is not here: her counter is an event menu, not a direct shop.
auto nationFameShop(const shops::Vendor& vendor) -> bool
{
    if (vendor.name == nullptr)
    {
        return false;
    }
    static constexpr const char* kNames[] = {
        "Albinie",           "Arachagnon",      "Arlenne",        "Aroro",           "Ashene",
        "Aveline",           "Balthilda",       "Benaige",        "Boncort",         "Boytz",
        "Brunhilde",         "Carautia",        "Carmelide",      "Charging_Chocobo","Ciqala",
        "Coullave",          "Croumangue",      "Deegis",         "Denvihr",         "Drozga",
        "Ensasa",            "Ferdoulemiont",   "Galvin",         "Gelzerio",        "Ghemi_Sinterilo",
        "Graine",            "Griselda",        "Guruna-Maguruna","Harmodios",       "Hilkomu-Makimu",
        "Hohbiba-Mubiba",    "Hortense",        "Justi",          "Khifo_Ryuhkowa",  "Kumama",
        "Kususu",            "Lusiane",         "Mamerie",        "Melloa",          "Miogique",
        "Mjoll",             "Mono_Nchaa",      "Neigepance",     "Ness_Rugetomal",  "Nogga",
        "Nuh_Celodehki",     "Numa",            "Olaf",           "Olwyn",           "Orez-Ebrez",
        "Ostalie",           "Pahya_Lolohoiv",  "Peritrage",      "Pikini-Mikini",   "Pirvidiauce",
        "Pohka_Chichiyowahl","Quesse",          "Raghd",          "Regine",          "Runito-Monito",   "Ryan",
        "Sawyer",            "Shilah",          "Shohrun-Tuhrun", "Sororo",          "Sugandhi",
        "Taajiji",           "Taniko-Maniko",   "Tavourine",      "Thadiene",        "Toji_Mumosulah",
        "Tomasa",            "Tya_Padolih",     "Uli_Pehkowa",    "Upih_Khachla",    "Wije_Tiren",
        "Zaira",             "Zemedars",        "Zhikkom",
    };
    return std::binary_search(std::begin(kNames), std::end(kNames), vendor.name, [](const char* a, const char* b) { return std::strcmp(a, b) < 0; });
}

// xi.shop.general opened with xi.fameArea.SELBINA_RABAO. Plain Selbina/Rabao counters (Falgima, Generoit) are not here.
auto selbinaFameShop(const shops::Vendor& vendor) -> bool
{
    if (vendor.name == nullptr)
    {
        return false;
    }
    static constexpr const char* kNames[] = {
        "Brave_Ox", "Brave_Wolf", "Chutarmire", "Dohdjuma", "Herminia", "Quelpia", "Scamplix", "Shiny_Teeth", "Torapiont",
    };
    return std::binary_search(std::begin(kNames), std::end(kNames), vendor.name, [](const char* a, const char* b) { return std::strcmp(a, b) < 0; });
}

// xi.shop.general opened with xi.fameArea.NORG. Solby-Maholby is a plain general and stays at the list.
auto norgFameShop(const shops::Vendor& vendor) -> bool
{
    return vendor.name != nullptr && std::strcmp(vendor.name, "Ghebi_Damomohe") == 0;
}

// xi.shop.general opened with xi.fameArea.JEUNO. Rank stays 11, so only SHOP_PRICE moves the gil.
auto jeunoFameShop(const shops::Vendor& vendor) -> bool
{
    if (vendor.name == nullptr)
    {
        return false;
    }
    static constexpr const char* kNames[] = { "Dabih_Jajalioh", "Macchi_Gazlitah" };
    return std::binary_search(std::begin(kNames), std::end(kNames), vendor.name, [](const char* a, const char* b) { return std::strcmp(a, b) < 0; });
}

// getFame caps at 2500. The shop script reads that capped value.
auto fameCapped(const CCharEntity* PChar, const uint8 nation) -> uint16
{
    return std::min<uint16>(fameOf(PChar, nation), 2500);
}

auto clampPriceRank(int rank) -> int
{
    if (rank < 1)
    {
        rank = 1;
    }
    if (rank > 21)
    {
        rank = 21;
    }
    return rank;
}

// scripts/globals/shop.lua getPriceRank, then floor(list * (111 - rank) / 100), then floor(that * SHOP_PRICE).
// A shop that does not pass a fame area charges the list. Proud Beard is 270, not 283, and is not multiplied.
auto nationBuyPrice(const CCharEntity* PChar, const shops::Vendor& vendor, const uint32 list) -> uint32
{
    if (list == 0 || PChar == nullptr)
    {
        return list;
    }
    const bool nation  = nationFameShop(vendor);
    const bool selbina = !nation && selbinaFameShop(vendor);
    const bool norg    = !nation && !selbina && norgFameShop(vendor);
    const bool jeuno   = !nation && !selbina && !norg && jeunoFameShop(vendor);
    if (!nation && !selbina && !norg && !jeuno)
    {
        return list;
    }

    int rank = 11;
    if (nation)
    {
        // Kazham and Mhaura are outside the three cities and still pass Windurst fame, then SHOP_PRICE.
        auto area = vendorNation(vendor.zone);
        if (area > 2)
        {
            area = 2;
        }
        // getFame caps each nation at 2500 before the rank math, the same as Selbina and Norg.
        const auto mine  = fameCapped(PChar, area);
        uint32     other = 0;
        for (uint8 n = 0; n < 3; ++n)
        {
            if (n != area)
            {
                other += fameCapped(PChar, n);
            }
        }
        const auto raw = static_cast<int64>(2400) + static_cast<int64>(mine) * 4 - static_cast<int64>(other) + 399;
        rank           = raw > 0 ? static_cast<int>(raw / 400) : 0;
    }
    else if (selbina)
    {
        // floor((1200 + Sandoria + Bastok - Windurst + 199) / 200). Zero fame is rank 6, the same 105%.
        const auto total = static_cast<int64>(fameCapped(PChar, 0)) + fameCapped(PChar, 1) - fameCapped(PChar, 2);
        const auto raw   = static_cast<int64>(1200) + total + 199;
        rank             = raw > 0 ? static_cast<int>(raw / 200) : 0;
    }
    else if (norg)
    {
        const auto norgFame = std::min<uint16>(PChar->profile.fame.Norg, 2500);
        const auto nations  = static_cast<int64>(fameCapped(PChar, 0)) + fameCapped(PChar, 1) + fameCapped(PChar, 2);
        const auto raw      = static_cast<int64>(7200) + static_cast<int64>(norgFame) * 12 - nations + 1199;
        rank                = raw > 0 ? static_cast<int>(raw / 1200) : 0;
    }
    rank = clampPriceRank(rank);
    const auto adjusted = std::max<uint32>(1, list * static_cast<uint32>(111 - rank) / 100);

    // main.SHOP_PRICE. 1.0 leaves the fame price unchanged. Every purse check uses this return.
    const auto mult = static_cast<double>(settingOr<float>("main.SHOP_PRICE", 1.0f));
    if (!(mult > 0.0) || std::abs(mult - 1.0) < 0.0000001)
    {
        return adjusted;
    }
    const auto scaled = std::floor(static_cast<double>(adjusted) * mult + 1e-6);
    if (scaled <= 1.0)
    {
        return 1;
    }
    if (scaled >= 4000000000.0)
    {
        return 4000000000u;
    }
    return static_cast<uint32>(scaled);
}

// Sororo, Kususu, and Regine stock Banish while their nation is not third.
auto banishStocked(const shops::Vendor& vendor) -> bool
{
    const auto nation = vendorNation(vendor.zone);
    if (nation > 2 || vendor.name == nullptr)
    {
        return false;
    }
    const bool counter = (vendor.zone == 235 && std::strcmp(vendor.name, "Sororo") == 0) ||
                         (vendor.zone == 240 && std::strcmp(vendor.name, "Kususu") == 0) ||
                         (vendor.zone == 232 && std::strcmp(vendor.name, "Regine") == 0);
    return counter && nationRank(nation) <= 2;
}

// Poison has its own turns, or every low black mage would stand in Sleep's queue.
auto sleepBuys(const bool sleep) -> sleepfix::BuyBook&
{
    static std::array<sleepfix::BuyBook, 2> books;
    return books[sleep ? 0 : 1];
}

// Stock that depends on a conquest place, so the generated table does not have it: Banish, and with PARTY_SLEEP_FIX
// the rows of bot_sleep_fix.h.
auto placeItem(const uint16 itemId) -> bool
{
    return itemId == kBanishScroll || (partySleepFixOn() && sleepfix::rankedItem(itemId)) || healergoal::isGoal(healerSpellGoalsOn(), itemId);
}

// HEALER_SPELL_GOALS: Cure II at this counter today. Quelpia always has it, the cities by conquest place.
auto cureIiOffer(const shops::Vendor& vendor) -> const shops::Offer*
{
    static constexpr shops::Offer kOffer{ healergoal::kScroll, healergoal::kPrice, 0, 0 };
    const auto* row = vendor.name != nullptr ? healergoal::rowAt(vendor.zone, vendor.name) : nullptr;
    if (row == nullptr)
    {
        return nullptr;
    }
    const uint8 rank = row->place == 3 ? uint8{ 0 } : nationRank(vendorNation(vendor.zone));
    return sleepfix::onShelf(row->place, rank, false) ? &kOffer : nullptr;
}

// Its walks take turns of their own: about 230 bots want it on the first day.
auto cureIiBuys() -> sleepfix::BuyBook&
{
    static sleepfix::BuyBook book;
    return book;
}

// On this counter now, judged the way xi.shop.nation judges it. nullptr: this vendor does not sell it today.
auto placeOffer(const shops::Vendor& vendor, const uint16 itemId) -> const shops::Offer*
{
    if (itemId == kBanishScroll)
    {
        return banishStocked(vendor) ? &kBanishOffer : nullptr;
    }
    if (healergoal::isGoal(healerSpellGoalsOn(), itemId))
    {
        return cureIiOffer(vendor);
    }
    if (!partySleepFixOn() || vendor.name == nullptr)
    {
        return nullptr;
    }
    static constexpr auto offers = []
    {
        std::array<shops::Offer, sleepfix::kRanked.size()> out{};
        for (std::size_t i = 0; i < out.size(); ++i)
        {
            out[i] = shops::Offer{ sleepfix::kRanked[i].item, sleepfix::kRanked[i].price, 0, 0 };
        }
        return out;
    }();
    const auto* row = sleepfix::rankedAt(vendor.zone, vendor.name, itemId);
    // Place 1 also asks the buyer's nation. No row here has it, so nobody counts as a citizen.
    if (row == nullptr || !sleepfix::onShelf(row->place, nationRank(vendorNation(vendor.zone)), false))
    {
        return nullptr;
    }
    return &offers[static_cast<std::size_t>(row - sleepfix::kRanked.data())];
}

auto offerOn(const shops::Vendor& vendor, const uint16 itemId) -> const shops::Offer*
{
    for (uint16 n = 0; n < vendor.count; ++n)
    {
        const auto& offer = shops::kOffers[vendor.first + n];
        if (offer.item == itemId)
        {
            return &offer;
        }
    }
    return placeOffer(vendor, itemId);
}

auto fishingPiece(const uint16 id, const uint8 level, const bool rod) -> bool
{
    if (rod ? !knownFishingRod(id) : !knownFishingBait(id))
    {
        return false;
    }
    const auto* PWeapon = dynamic_cast<const CItemWeapon*>(xi::items::lookup(id));
    return PWeapon != nullptr && PWeapon->getSkillType() == xi::SkillType::Fishing && PWeapon->getReqLvl() <= level;
}

auto holdingFishing(CCharEntity* PChar, const bool rod) -> bool
{
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return false;
    }
    const auto level = PChar->GetMLevel();
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (PItem != nullptr && fishingPiece(PItem->getID(), level, rod))
        {
            return true;
        }
    }
    const auto* PWorn = PChar->getEquip(rod ? SLOT_RANGED : SLOT_AMMO);
    return PWorn != nullptr && fishingPiece(PWorn->getID(), level, rod);
}

auto cheapestFishing(CCharEntity* PChar, const bool rod) -> uint16
{
    const auto level = PChar->GetMLevel();
    uint16 best  = 0;
    uint32 price = 0xFFFFFFFFu;
    for (const auto& [item, list] : gByItem)
    {
        if (!fishingPiece(item, level, rod))
        {
            continue;
        }
        for (const auto& shelf : list)
        {
            const auto& vendor = shops::kVendors[shelf.vendor];
            const auto& offer  = shops::kOffers[shelf.offer];
            if (!openNow(vendor) || !rankOk(PChar, offer) || vendorUnreached(PChar, vendor) || offer.price >= price)
            {
                continue;
            }
            best  = item;
            price = offer.price;
        }
    }
    return best;
}

// SELL_LOOT: this bot wanted something and could not pay. Its next look at the bag may walk to another zone's vendor.
void noteBroke(Bot& bot)
{
    if (sellLootOn())
    {
        bot.brokeUntil = timer::now() + std::chrono::milliseconds(sellloot::kBrokeMs);
    }
}

void noteNoGil(Bot& bot)
{
    noteBroke(bot);
    if (bot.shopGilNoted)
    {
        return;
    }
    bot.shopGilNoted = true;
    ShowInfoFmt("bots: {} skips shopping: no gil", bot.name);
}

void sendTalk(Bot& bot, PacketSystem& packets, const CBaseEntity* PNpc)
{
    auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
    auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
    action->UniqueNo = PNpc->id;
    action->ActIndex = PNpc->targid;
    action->ActionID = GP_CLI_COMMAND_ACTION_ACTIONID::Talk;
    send(bot, packets, *packet);
}

void endEvent(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 option = 0)
{
    if (PChar->currentEvent == nullptr)
    {
        return;
    }
    const auto* PTarget = PChar->currentEvent->targetEntity;
    auto        packet  = makePacket<GP_CLI_COMMAND_EVENTEND>();
    auto*       end     = packet->as<GP_CLI_COMMAND_EVENTEND>();
    end->UniqueNo       = PTarget != nullptr ? PTarget->id : PChar->id;
    end->ActIndex       = PTarget != nullptr ? PTarget->targid : PChar->targid;
    end->EndPara        = option;
    end->Mode           = static_cast<uint16_t>(GP_CLI_COMMAND_EVENTEND_MODE::End);
    end->EventNum       = static_cast<uint16_t>(PChar->getZone());
    end->EventPara      = static_cast<uint16_t>(PChar->currentEvent->eventId);
    send(bot, packets, *packet);
}

auto findNpc(CCharEntity* PChar, const std::string& name) -> CNpcEntity*
{
    CNpcEntity* found = nullptr;
    PChar->loc.zone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (found == nullptr && PNpc->getName() == name)
            {
                found = PNpc;
            }
        });
    return found;
}

auto lootKeeps(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool; // SELL_LOOT, below

// Medicines, ninja tools, and automaton oil. The restock puts these back by id; selling them would just buy the same trip again.
// Rods, bait, and fish are tradeKept. A beastmaster's extra fish is the exception. Rare, Ex, and NoSale never go to a vendor.
// An unlearned spell scroll stays until it is used, so a full bag does not sell the early buy.
auto keepItem(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    // SELL_LOOT: one rule for every sale, stricter about quest items, food and medicine, and it lets spare gear go.
    if (sellLootOn())
    {
        return lootKeeps(bot, PChar, PItem);
    }
    // An auction or bazaar claim always wins. NPC sell, including a beastmaster's extra fish, gets what that left behind.
    if (auctionProtects(bot, PChar, PItem) || bazaarProtects(bot, PChar, PItem))
    {
        return true;
    }
    // Ahead of the craft-material keep. A stack an in-band recipe still needs does not come back true here.
    if (bstFishToVendor(bot, PChar, PItem))
    {
        return false;
    }
    if (keptScroll(PChar, PItem))
    {
        return true;
    }
    const auto id = PItem->getID();
    if (foodKept(PChar, PItem))
    {
        return true;
    }
    if (id == kEchoDrops || id == kSilentOil || id == kPrismPowder || id == 18731 || id == static_cast<uint16>(ITEMID::SHIHEI))
    {
        return true;
    }
    if (tradeKept(id) || wageKeepsCraft(bot, PChar, PItem) || id == bot.wantedItem || id == bot.farmItem)
    {
        return true;
    }
    // S415 R51: a gathering tool bought before the walk is not junk. R51c: up to kGatherToolKeep of each.
    if (keepsGatherTool(PChar, PItem))
    {
        return true;
    }
    if (PItem->isType(ITEM_EQUIPMENT) || PItem->isType(ITEM_WEAPON) || PItem->isType(ITEM_LINKSHELL))
    {
        return true;
    }
    if (PItem->hasFlag(xi::ItemFlag::NoSale) || PItem->hasFlag(xi::ItemFlag::Rare) || PItem->hasFlag(xi::ItemFlag::Exclusive) ||
        PItem->hasFlag(xi::ItemFlag::Linkshell))
    {
        return true;
    }
    if (PItem->getBasePrice() == 0 || PItem->isBusy())
    {
        return true;
    }
    for (uint8 slot = 0; slot < 16; ++slot)
    {
        if (PChar->getEquip(static_cast<SLOTTYPE>(slot)) == PItem)
        {
            return true;
        }
    }
    return false;
}

auto freeRoom(CCharEntity* PChar) -> int
{
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    return PBag != nullptr ? static_cast<int>(PBag->GetFreeSlotsCount()) : -1;
}

} // namespace

auto coreShopTrip(const Bot& bot) -> bool;

// S415 R33: set while startCorePartyTrip begins its trip (the first-spell errand), so beginTrip lets it start (item 6).
static bool coreErrandBegin = false;

// S415 R32 (PARTY_LOCAL_FIRST): see bots.h. A member's trip ends on joining (onShopTrip, notePlayerFollow); this is the
// leader's: recruiting, leading a party, its party heading out.
auto leadHoldsShop(const Bot& bot, const CCharEntity* PChar, const xi::ZoneId vendorZone, const timer::time_point begun, const bool errand) -> bool
{
    if (!partyLocalFirstOn() || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    const bool leadsParty = PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && PChar->PParty->members.size() >= 2;
    // S415 R33 (7): recruitFor checks the row is still this character's (attached): a former leader whose row formParties
    // has not moved yet is not leading. A row reached through the party counts only for its leader.
    const auto* found = recruitFor(PChar);
    const auto* rec   = found != nullptr && (leadsParty || (PChar->PParty == nullptr && found->leaderId == PChar->id)) ? found : nullptr;
    idleparty::LeadShopFacts f;
    f.on         = true;
    f.errand     = errand;
    f.leads      = leadsParty || rec != nullptr;
    f.tripBefore = rec != nullptr && begun != timer::time_point{} && begun < rec->since;
    f.campOrOut  = (rec != nullptr && (rec->campAvg > 0 || rec->atCamp)) || bot.headingOut || bot.returnUntil != timer::time_point{};
    f.otherZone  = vendorZone != PChar->getZone();
    return idleparty::leadDropsShop(f);
}

void dropLeadShop(Bot& bot, const CCharEntity* PChar)
{
    // S415 R33 (6): the first-spell errand (partyErrand, or a core trip before it is stamped) is never dropped.
    if (bot.shop && leadHoldsShop(bot, PChar, bot.shop->zone, bot.shop->begun, bot.shop->partyErrand || coreShopTrip(bot)))
    {
        noteShopStop(bot, "leads a party");
    }
}

namespace
{

void beginTrip(Bot& bot, CCharEntity* PChar, const uint16 vendorIndex, const bool selling, const timer::time_point tick)
{
    const auto& vendor = shops::kVendors[vendorIndex];
    // S415 R32: no new trip that a leader would drop at once (the callers see no bot.shop: no trip).
    if (leadHoldsShop(bot, PChar, static_cast<xi::ZoneId>(vendor.zone), tick, coreErrandBegin))
    {
        return;
    }
    ShopTrip    trip;
    trip.selling  = selling;
    trip.vendor   = vendorIndex;
    trip.zone     = static_cast<xi::ZoneId>(vendor.zone);
    trip.spot.x   = vendor.x;
    trip.spot.y   = vendor.y;
    trip.spot.z   = vendor.z;
    trip.npcName  = vendor.name;
    trip.guild    = vendor.guild != 0;
    trip.budget   = budgetOf(PChar);
    trip.until    = tick + kShopCap;
    trip.begun    = tick;
    // A cross-zone walk the hop cap already accepted was dying on the 20 minute shop cap.
    if (PChar != nullptr && static_cast<uint16>(PChar->getZone()) != vendor.zone)
    {
        const auto minutes = std::max<uint32>(20u, moveHopMinutes() + 15u);
        trip.until         = tick + std::chrono::minutes(minutes);
    }
    bot.shop = std::move(trip);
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

// Slot 0 of the inventory is the gil row (item 65535). pay() writes that quantity, then setQuantity.
// A statement that changes no row still returns a result, so memory can drop while the row stays put.
auto gilSaved(const uint32 charId) -> std::pair<bool, uint32>
{
    const auto rset = db::preparedStmt("SELECT quantity FROM char_inventory WHERE charid = ? AND location = 0 AND slot = 0 AND itemId = ? LIMIT 1",
                                       charId, static_cast<uint16>(ITEMID::GIL));
    if (rset && rset->rowsCount() != 0 && rset->next())
    {
        return { true, rset->get<uint32>("quantity") };
    }
    return { false, 0 };
}

// The shop handler already inserted this stack. DropItem is the removal 0x028 uses when the recycle bin is off.
// With the bin on, that packet only moves the piece, and a moved piece is still a grant.
void takeBack(CCharEntity* PChar, const uint16 item, const uint16 qty, const std::vector<std::pair<uint8, uint32>>& held)
{
    if (PChar == nullptr || item == 0 || qty == 0)
    {
        return;
    }
    bool equipped = false;
    for (uint8 slot = SLOT_MAIN; slot <= SLOT_BACK; ++slot)
    {
        if (const auto* PWorn = PChar->getEquip(static_cast<SLOTTYPE>(slot)); PWorn != nullptr && PWorn->getID() == item)
        {
            charutils::UnequipItem(PChar, slot);
            equipped = true;
        }
    }
    if (equipped)
    {
        charutils::SaveCharEquip(PChar);
    }
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return;
    }
    uint8  dropAt = 0xFF;
    uint32 extra  = 0;
    for (uint8 at = 1; at <= PBag->GetSize(); ++at)
    {
        auto* PItem = PBag->GetItem(at);
        if (PItem == nullptr || PItem->getID() != item || PItem->getQuantity() == 0)
        {
            continue;
        }
        uint32 prev = 0;
        for (const auto& [slot, have] : held)
        {
            if (slot == at)
            {
                prev = have;
                break;
            }
        }
        if (PItem->getQuantity() <= prev)
        {
            continue;
        }
        const auto added = std::min<uint32>(PItem->getQuantity() - prev, qty);
        // A fresh stack of exactly what was bought, ahead of taking one off an older stack.
        if (held.empty() && PItem->getQuantity() == qty)
        {
            dropAt = at;
            extra  = added;
            break;
        }
        if (dropAt == 0xFF)
        {
            dropAt = at;
            extra  = added;
        }
    }
    if (dropAt == 0xFF || extra == 0)
    {
        return;
    }
    charutils::DropItem(PChar, xi::Container::Inventory, dropAt, static_cast<int32>(extra), item);
}

enum class Charge : uint8
{
    NoGil, // memory gil did not drop; the handler did not sell it
    Lost,  // memory dropped, the gil row did not
    Kept,
};

struct Charged
{
    Charge kind{ Charge::NoGil };
    uint32 memory{}; // gil in the bag after the handler, before any put-back
    bool   found{};
    uint32 saved{};
};

// One trip buys several pieces. Each one is kept, oldest dropped when the list is full.
void rememberCharge(Bot& bot, const uint16 item, const uint16 qty, const uint32 gil, const uint32 cost)
{
    if (item == 0 || qty == 0 || cost == 0)
    {
        return;
    }
    if (bot.paidN >= kPaidCharges)
    {
        for (uint8 i = 1; i < kPaidCharges; ++i)
        {
            bot.paid[i - 1] = bot.paid[i];
        }
        bot.paidN = static_cast<uint8>(kPaidCharges - 1);
    }
    bot.paid[bot.paidN++] = PaidCharge{ item, qty, gil, cost, timer::now() };
}

auto chargeOf(Bot& bot, CCharEntity* PChar, const uint16 item, const uint16 qty, const uint32 before, const std::vector<std::pair<uint8, uint32>>& held) -> Charged
{
    Charged out;
    out.memory = gilOf(PChar);
    if (out.memory >= before)
    {
        return out;
    }
    const auto [found, saved] = gilSaved(PChar->id);
    out.found = found;
    out.saved = saved;
    const auto putBack = [&](const uint32 qtyGil)
    {
        if (auto* PBag = PChar->getStorage(xi::Container::Inventory); PBag != nullptr)
        {
            if (auto* PGil = PBag->GetItem(0); PGil != nullptr && PGil->getID() == static_cast<uint16>(ITEMID::GIL))
            {
                PGil->setQuantity(qtyGil);
            }
        }
    };
    // The row could not be read. Memory has already dropped. Taking the item back would lose both.
    // Leave the purchase. A reload that puts the old gil back still settles this charge.
    if (!found)
    {
        rememberCharge(bot, item, qty, out.memory, before - out.memory);
        out.kind = Charge::Kept;
        return out;
    }
    if (saved <= out.memory)
    {
        if (saved < out.memory)
        {
            putBack(saved);
        }
        rememberCharge(bot, item, qty, gilOf(PChar), before - gilOf(PChar));
        out.kind = Charge::Kept;
        return out;
    }
    putBack(saved);
    takeBack(PChar, item, qty, held);
    out.kind = Charge::Lost;
    return out;
}

// Never shortens a wait that is already longer. The early buy's failure paths share this.
// A vendor whose menu did not open stops every shop errand of that bot for a while. Without it the next tick
// picked the same vendor again: one bot logged "did not open" every 0.8 s for eight hours.
std::map<uint32, timer::time_point> gShutOut;

void noteShutOut(const Bot& bot)
{
    gShutOut[bot.charId] = timer::now() + std::chrono::minutes(15);
}

auto shutOut(const Bot& bot) -> bool
{
    const auto it = gShutOut.find(bot.charId);
    if (it == gShutOut.end())
    {
        return false;
    }
    if (timer::now() >= it->second)
    {
        gShutOut.erase(it);
        return false;
    }
    return true;
}

void waitEarly(Bot& bot, const timer::time_point tick, const std::chrono::minutes wait)
{
    const auto until = tick + wait;
    if (bot.earlyBuyAt < until)
    {
        bot.earlyBuyAt = until;
    }
}

void clearCoreFund(Bot& bot)
{
    bot.coreFund      = 0;
    bot.coreFundItem  = 0;
    bot.coreFundJob   = 0;
    bot.coreFundLevel = 0;
    bot.coreFundWatch = false;
    bot.coreFundAt    = {};
    // The minute cache would otherwise still say "buy that scroll" after the earmark is gone.
    bot.wageUntil = {};
}

// `watch` is set when the gil is already in hand and the buy trip is the one that must spend it.
// A fund sell sets it false: that sell's own end is not the trip that failed to buy.
void noteCoreFund(Bot& bot, CCharEntity* PChar, const uint16 item, const uint32 gil, const bool watch)
{
    bot.coreFund      = gil;
    bot.coreFundItem  = item;
    bot.coreFundJob   = PChar != nullptr ? static_cast<uint8>(PChar->GetMJob()) : static_cast<uint8>(0);
    bot.coreFundLevel = PChar != nullptr ? PChar->GetMLevel() : static_cast<uint8>(0);
    bot.coreFundWatch = watch;
    bot.coreFundAt    = timer::now();
}

// A job or level change drops the earmark. So does thirty minutes, and learning the spell it was raised for.
// The scroll it was raised for may no longer be the one. A weapon or armour buy must not wait on what is left.
void dropStaleCoreFund(Bot& bot, CCharEntity* PChar)
{
    if (bot.coreFund == 0 && bot.coreFundItem == 0)
    {
        return;
    }
    if (bot.coreFundAt == timer::time_point{} || timer::now() >= bot.coreFundAt + std::chrono::minutes(30))
    {
        clearCoreFund(bot);
        return;
    }
    const auto job   = PChar != nullptr ? static_cast<uint8>(PChar->GetMJob()) : static_cast<uint8>(0);
    const auto level = PChar != nullptr ? PChar->GetMLevel() : static_cast<uint8>(0);
    if (PChar == nullptr || job != bot.coreFundJob || level != bot.coreFundLevel)
    {
        clearCoreFund(bot);
        return;
    }
    if (bot.coreFundItem > kScrollBase)
    {
        const auto spellId = static_cast<uint16>(bot.coreFundItem - kScrollBase);
        if (spellId < MAX_SPELL_ID && charutils::hasSpell(PChar, spellId) != 0)
        {
            clearCoreFund(bot);
        }
    }
}

void noteNoVendor(uint32 charId, uint16 item); // below: an item no counter sells, for 6 hours

auto gilHour() -> sellloot::Hour&;
auto spendKind(CCharEntity* PChar, const CItem* PItem) -> sellloot::Spend;
auto presellOne(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool;

auto buyOne(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    auto& trip = *bot.shop;
    // A shop menu left open blocks the scroll read on the next tick.
    // csid 603 completes Flyers on every option, so it is aborted. csid 510's option 0 opens the page again.
    const auto closeMenu = [&]()
    {
        if (!PChar->isInEvent())
        {
            return;
        }
        const auto id = PChar->currentEvent != nullptr ? PChar->currentEvent->eventId : -1;
        // The trip name stays "Regine" for the whole walk. Only her own cutscene is special.
        const bool regine = regineCutscene(PChar);
        if (regine && id == 603)
        {
            abortOpenEvent(PChar);
            return;
        }
        if (regine && id == 510)
        {
            return;
        }
        endEvent(bot, packets, PChar);
    };
    const auto stopTrip = [&](const char* why)
    {
        closeMenu();
        noteShopStop(bot, why);
    };
    if (trip.guild && !openNow(shops::kVendors[trip.vendor]))
    {
        ShowInfoFmt("bots: {} skips shopping: {} is closed", bot.name, prettyName(trip.npcName));
        trip.stopLogged = true;
        releaseShop(bot);
        return false;
    }
    if (trip.next >= trip.count)
    {
        if (trip.spent == 0)
        {
            ShowInfoFmt("bots: {} skips shopping: {} is not stocking it", bot.name, prettyName(trip.npcName));
            trip.stopLogged = true;
        }
        releaseShop(bot);
        return false;
    }

    if (presellOne(bot, packets, PChar))
    {
        return true;
    }
    const auto& line = trip.line[trip.next];
    const auto* PItem = xi::items::lookup(line.item);
    if (PItem == nullptr)
    {
        ++trip.next;
        return true;
    }
    const auto before = gilOf(PChar);
    uint16     qty    = line.qty;
    const auto stack  = static_cast<uint16>(std::min<uint32>(PItem->getStackSize(), 99));
    qty               = std::min(qty, stack);
    std::vector<std::pair<uint8, uint32>> held;
    if (auto* PBag = PChar->getStorage(xi::Container::Inventory); PBag != nullptr)
    {
        for (uint8 at = 1; at <= PBag->GetSize(); ++at)
        {
            if (const auto* PHave = PBag->GetItem(at); PHave != nullptr && PHave->getID() == line.item)
            {
                held.emplace_back(at, PHave->getQuantity());
            }
        }
    }
    // The server never adds a bought item to an existing stack (CItemContainer::InsertItem needs a free slot),
    // so a full bag is "no room" even with a partial stack of the same item.
    const auto stackTakes = [&]() -> bool { return freeRoom(PChar) > 0; };
    // Inventory only: getItemCount also counts the satchel, safe and wardrobes, which a buy never fills.
    const auto invCount = [&]() -> uint32
    {
        uint32 n = 0;
        if (auto* PBag = PChar->getStorage(xi::Container::Inventory); PBag != nullptr)
        {
            for (uint8 at = 1; at <= PBag->GetSize(); ++at)
            {
                if (const auto* PHave = PBag->GetItem(at); PHave != nullptr && PHave->getID() == line.item)
                {
                    n += PHave->getQuantity();
                }
            }
        }
        return n;
    };

    if (trip.guild)
    {
        if (PChar->guildShopNpc_.UniqueNo == 0)
        {
            ShowInfoFmt("bots: {} skips shopping: {} did not open", bot.name, prettyName(trip.npcName));
            noteShutOut(bot);
            trip.stopLogged = true;
            releaseShop(bot);
            return false;
        }
        auto  packet = makePacket<GP_CLI_COMMAND_GUILD_BUY>();
        auto* buy    = packet->as<GP_CLI_COMMAND_GUILD_BUY>();
        buy->ItemNo            = line.item;
        buy->ItemNum           = static_cast<uint8>(qty);
        buy->PropertyItemIndex = 0;
        send(bot, packets, *packet);
    }
    else
    {
        if (PChar->Container == nullptr || PChar->Container->getExSize() == 0)
        {
            ShowInfoFmt("bots: {} skips shopping: {} did not open", bot.name, prettyName(trip.npcName));
            noteShutOut(bot);
            trip.stopLogged = true;
            releaseShop(bot);
            return false;
        }
        int slot = -1;
        for (uint8 i = 0; i < PChar->Container->getExSize(); ++i)
        {
            if (PChar->Container->getItemID(i) == line.item)
            {
                slot = i;
                break;
            }
        }
        if (slot < 0)
        {
            // PARTY_SLEEP_FIX: the nation lost its place during the walk. Not asked again for 6 hours, or until a place changes.
            if (partySleepFixOn() && sleepfix::rankedItem(line.item))
            {
                noteNoVendor(bot.charId, line.item);
            }
            ++trip.next;
            if (trip.next >= trip.count)
            {
                stopTrip(trip.spent > 0 ? "bought" : "not stocking");
                return false;
            }
            return true;
        }
        const auto price = PChar->Container->getQuantity(static_cast<uint8>(slot));
        const auto left  = trip.budget > trip.spent ? trip.budget - trip.spent : 0;
        // The fare here may have come out of the same purse, so what must stay in it is asked again at the counter.
        const bool keeps = !partySleepFixOn() || line.item != sleepfix::kSleepScroll || sleepfix::covers(gilOf(PChar), price);
        if (price == 0 || price > left || !keeps)
        {
            ++trip.next;
            if (trip.next >= trip.count)
            {
                stopTrip(trip.spent > 0 ? "bought" : (price == 0 ? "not stocking" : "can't pay"));
                return false;
            }
            return true;
        }
        qty = std::min<uint16>(qty, static_cast<uint16>(left / price));
        if (qty == 0)
        {
            ++trip.next;
            if (trip.next >= trip.count)
            {
                stopTrip(trip.spent > 0 ? "bought" : "can't pay");
                return false;
            }
            return true;
        }
        if (!stackTakes())
        {
            stopTrip("no room");
            return false;
        }
        auto  packet        = makePacket<GP_CLI_COMMAND_SHOP_BUY>();
        auto* buy           = packet->as<GP_CLI_COMMAND_SHOP_BUY>();
        buy->ItemNum           = qty;
        buy->ShopItemIndex     = static_cast<uint16>(slot);
        buy->PropertyItemIndex = 0;
        send(bot, packets, *packet);
    }

    const auto charge = chargeOf(bot, PChar, line.item, qty, before, held);
    if (charge.kind == Charge::Lost)
    {
        ShowInfoFmt("bots: {}'s purchase of {} {} from {} did not keep the gil (memory {}, saved {})", bot.name, qty, itemLabel(line.item),
                    prettyName(trip.npcName), charge.memory, charge.found ? std::to_string(charge.saved) : std::string("none"));
        if (const auto* PBought = xi::items::lookup(line.item); PBought != nullptr && PBought->isType(ITEM_WEAPON))
        {
            bot.weaponTryAt = timer::now() + std::chrono::minutes(1);
        }
    }
    else if (charge.kind == Charge::Kept)
    {
        const auto cost = before - gilOf(PChar);
        trip.spent += cost;
        if (sellLootOn())
        {
            gilHour().spend(spendKind(PChar, xi::items::lookup(line.item)), cost);
        }
        // Only a buy of the scroll the fund was raised for clears it. Another scroll leaves the earmark.
        if (!trip.selling && bot.coreFundItem != 0 && line.item == bot.coreFundItem)
        {
            clearCoreFund(bot);
        }
        ShowInfoFmt("bots: {} buys {} {} from {} at {} for {}g", bot.name, qty, itemLabel(line.item), prettyName(trip.npcName),
                    zoneLabel(PChar->getZone()), cost);
        if (foodReserve(PChar, line.item) != 0)
        {
            noteFoodBought(qty);
        }
        // S415 R51c: the tool buyGatherTool set out for ("heads to buy a <tool>"), now actually bought.
        if (line.item == bot.wantTool && triptime::isGatherTool(line.item))
        {
            ShowInfoFmt("bots: {} buys a {} before gathering ({}g)", bot.name, triptime::gatherToolName(line.item), cost);
        }
        // Cure, Dia, Banish, and the six elementals. Read within a minute; a five-minute skip used to outlast the bag.
        switch (line.item)
        {
            case 4609:
            case 4631:
            case 4636:
            case 4752:
            case 4757:
            case 4762:
            case 4767:
            case 4772:
            case 4777:
                bot.scrollOwedItem  = line.item;
                bot.scrollOwedUntil = timer::now() + std::chrono::minutes(1);
                bot.scrollOwedNpc   = trip.npcId;
                break;
            default:
                if ((partySleepFixOn() && sleepfix::rankedItem(line.item)) || healergoal::isGoal(healerSpellGoalsOn(), line.item))
                {
                    bot.scrollOwedItem  = line.item;
                    bot.scrollOwedUntil = timer::now() + std::chrono::minutes(1);
                    bot.scrollOwedNpc   = trip.npcId;
                }
                break;
        }
        if (trip.smallPurse)
        {
            ShowInfoFmt("bots: {} spends {} of {} on {} (small purse)", bot.name, cost, before, itemLabel(line.item));
        }
        // Equip now. The next tick may already be a zone, and a zone loads whatever char_equip had.
        // A small-purse weapon or armour piece is worn the same way. A scroll is not equipment.
        if (playerItemsOn() || trip.smallPurse)
        {
            if (const auto* PBought = xi::items::lookup(line.item); PBought != nullptr && (PBought->isType(ITEM_EQUIPMENT) || PBought->isType(ITEM_WEAPON)))
            {
                askRegear(bot, "shop", line.item);
                wearOwned(bot, packets, PChar);
            }
        }
    }
    uint32 had = 0;
    for (const auto& heldRow : held)
    {
        had += heldRow.second;
    }
    const auto nowCount = invCount();
    if (charge.kind != Charge::Kept && nowCount <= had)
    {
        // No room blocks every later line. A full bag is "no room" even with a partial stack (the server never stacks a buy).
        // One refused line does not: the rest of the list can still be bought.
        if (!stackTakes())
        {
            stopTrip("no room");
            return false;
        }
        ++trip.next;
        if (trip.next >= trip.count)
        {
            stopTrip(charge.kind == Charge::Lost ? "didn't keep" : "didn't take");
            return false;
        }
        return true;
    }
    ++trip.next;
    if (trip.next >= trip.count)
    {
        closeMenu();
        releaseShop(bot);
        return false;
    }
    return true;
}

// SELL_LOOT's hour, and the walks started to each vendor.
auto gilHour() -> sellloot::Hour&
{
    static sellloot::Hour hour;
    return hour;
}

auto lootCrowd() -> sellloot::CrowdBook&
{
    static sellloot::CrowdBook book;
    return book;
}

// The two packets a client sends for one stack. The gil it brought; 0: the server refused it.
auto sellSlot(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint8 slot, const uint16 id, const uint32 qty) -> uint32
{
    const auto before = gilOf(PChar);
    auto       ask    = makePacket<GP_CLI_COMMAND_SHOP_SELL_REQ>();
    auto*      req    = ask->as<GP_CLI_COMMAND_SHOP_SELL_REQ>();
    req->ItemNum      = qty;
    req->ItemNo       = id;
    req->ItemIndex    = slot;
    send(bot, packets, *ask);

    auto  confirm = makePacket<GP_CLI_COMMAND_SHOP_SELL_SET>();
    confirm->as<GP_CLI_COMMAND_SHOP_SELL_SET>()->SellFlag = 1;
    send(bot, packets, *confirm);

    const auto after = gilOf(PChar);
    const auto got   = after > before ? after - before : 0u;
    if (got > 0 && sellLootOn())
    {
        gilHour().earned += got;
        ++gilHour().sales;
    }
    return got;
}

// SELL_LOOT: at the counter with something to buy, the surplus goes first, a stack a tick. True: one was offered.
auto presellOne(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    auto& trip = *bot.shop;
    if (!sellLootOn() || trip.presold || trip.selling || trip.guild)
    {
        return false;
    }
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    // Regine's page is an event, and the server takes no sale during one.
    if (PBag == nullptr || PChar->isInEvent() || PChar->Container == nullptr || PChar->Container->getExSize() == 0)
    {
        return false;
    }
    for (uint8 at = trip.sellFrom; at <= PBag->GetSize(); ++at)
    {
        const auto* PItem = PBag->GetItem(at);
        const auto* lines = trip.line;
        if (PItem == nullptr || keepItem(bot, PChar, PItem) ||
            std::any_of(lines, lines + trip.count, [&](const ShopBuy& want) { return want.item == PItem->getID(); }))
        {
            continue;
        }
        const auto qty = static_cast<uint32>(PItem->getQuantity());
        trip.sellFrom  = static_cast<uint8>(at + 1);
        if (const auto got = sellSlot(bot, packets, PChar, at, PItem->getID(), qty); got > 0)
        {
            trip.earned += got;
            trip.sold = static_cast<uint16>(std::min<uint32>(static_cast<uint32>(trip.sold) + qty, 65535));
        }
        return true;
    }
    trip.presold = true;
    return false;
}

auto spendKind(CCharEntity* PChar, const CItem* PItem) -> sellloot::Spend
{
    if (PItem == nullptr)
    {
        return sellloot::Spend::Other;
    }
    if (const auto category = PItem->getAHCat(); category >= 28 && category <= 32)
    {
        return sellloot::Spend::Scroll;
    }
    else if (category == 33)
    {
        return sellloot::Spend::Medicine;
    }
    else if (category >= 52 && category <= 58)
    {
        return sellloot::Spend::Food;
    }
    if (triptime::isGatherTool(PItem->getID()) || knownFishingRod(PItem->getID()) || knownFishingBait(PItem->getID()))
    {
        return sellloot::Spend::Tool;
    }
    if (foodReserve(PChar, PItem->getID()) != 0)
    {
        return sellloot::Spend::Food;
    }
    return PItem->isType(ITEM_EQUIPMENT) || PItem->isType(ITEM_WEAPON) ? sellloot::Spend::Gear : sellloot::Spend::Other;
}

// Pre-GIL1, and GIL_WAGE off: a sell that finishes logs this, then releaseShop logs "stops shopping: sold".
// shopLogChoice::oldSells is that line. The wage-on sells line is releaseShop, and it does not set oldSells.
void logPreWageSell(const Bot& bot)
{
    if (!bot.shop)
    {
        return;
    }
    ShopLogFacts facts;
    facts.wageOn    = gilWageOn();
    facts.sold      = bot.shop->sold > 0 || bot.shop->earned > 0;
    facts.soldItems = bot.shop->sold > 0;
    facts.source    = ShopLogSource::Release;
    if (!shopLogChoice(facts).oldSells)
    {
        return;
    }
    ShowInfoFmt("bots: {} sells {} items to {} for {}g", bot.name, bot.shop->sold, prettyName(bot.shop->npcName), bot.shop->earned);
}

auto sellOne(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    auto& trip = *bot.shop;
    // A wage sell keeps going through the surplus pile. The earmark is noted once the purse covers the
    // piece, and the buy is the next trip. A core-scroll sell without the wage stops at that figure.
    // The next buy may spend that figure. A direct buy at or above 1000 gil keeps the share.
    // GIL_WAGE off never sets wage, so the earmark is refreshed every time, as before.
    if (trip.fundGil != 0 && gilAboveFloor(PChar) >= trip.fundGil)
    {
        const bool same = trip.fundItem != 0 && static_cast<uint8>(PChar->GetMJob()) == trip.fundJob && PChar->GetMLevel() == trip.fundLevel;
        // A wage trip notes the earmark once. Later stacks must not push the 30 minute clock.
        // A different amount, or any non-wage sell, still refreshes it: fundMet compares the figures.
        const bool skip = trip.wage && trip.fundNoted && bot.coreFundItem == trip.fundItem && bot.coreFund == trip.fundGil;
        if (same && !skip)
        {
            noteCoreFund(bot, PChar, trip.fundItem, trip.fundGil, false);
            trip.fundNoted = true;
        }
        else if (!same)
        {
            clearCoreFund(bot);
        }
        if (!trip.wage)
        {
            logPreWageSell(bot);
            releaseShop(bot);
            return false;
        }
    }
    if (!trip.wage && !trip.loot && !sellLootOn() && trip.fundGil == 0 && freeRoom(PChar) >= kBagRoom)
    {
        logPreWageSell(bot);
        releaseShop(bot);
        return false;
    }
    if (PChar->Container == nullptr || PChar->Container->getExSize() == 0)
    {
        ShowInfoFmt("bots: {} skips shopping: {} did not open", bot.name, prettyName(trip.npcName));
        bot.shopNoSell = true;
        noteShutOut(bot);
        trip.stopLogged = true;
        releaseShop(bot);
        return false;
    }

    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        bot.shopNoSell = true;
        releaseShop(bot);
        return false;
    }
    uint8       slot = 0;
    const CItem* PSell = nullptr;
    for (uint8 at = trip.sellFrom; at <= PBag->GetSize(); ++at)
    {
        const auto* PItem = PBag->GetItem(at);
        if (PItem == nullptr || PItem->isBusy() || keepItem(bot, PChar, PItem))
        {
            continue;
        }
        slot  = at;
        PSell = PItem;
        break;
    }
    if (PSell == nullptr)
    {
        if (trip.sold == 0)
        {
            ShowInfoFmt("bots: {} skips shopping: nothing to sell", bot.name);
            trip.stopLogged = true;
        }
        if (freeRoom(PChar) < kBagRoom)
        {
            bot.shopNoSell = true;
        }
        logPreWageSell(bot);
        releaseShop(bot);
        return false;
    }

    const auto qty = static_cast<uint32>(PSell->getQuantity());
    if (const auto got = sellSlot(bot, packets, PChar, slot, PSell->getID(), qty); got > 0)
    {
        trip.earned += got;
        trip.sold = static_cast<uint16>(std::min<uint32>(static_cast<uint32>(trip.sold) + qty, 65535));
    }
    else
    {
        trip.sellFrom = static_cast<uint8>(slot + 1);
    }
    return true;
}

} // namespace

// 510 and 603 are Regine's in Port San d'Oria. Elsewhere those numbers belong to other NPCs.
auto regineCutscene(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || !PChar->isInEvent() || PChar->currentEvent == nullptr)
    {
        return false;
    }
    const auto id = PChar->currentEvent->eventId;
    if (id != 510 && id != 603)
    {
        return false;
    }
    const auto* target = PChar->currentEvent->targetEntity;
    if (target != nullptr)
    {
        return target->getName() == "Regine";
    }
    return PChar->getZone() == xi::ZoneId::PortSanDoria;
}

// Leaves the event without onEventFinish. Regine's csid 603 completes Flyers for Regine on every option,
// so that cutscene cannot be ended with a packet. This is the same release the server uses for a skipped event.
void abortOpenEvent(CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->currentEvent == nullptr || !PChar->isInEvent())
    {
        return;
    }
    PChar->inSequence = false;
    PChar->pushPacket<GP_SERV_COMMAND_EVENTUCOFF>(PChar, GP_SERV_COMMAND_EVENTUCOFF_MODE::CancelEvent);
    PChar->pushPacket<GP_SERV_COMMAND_EVENTUCOFF>(PChar, GP_SERV_COMMAND_EVENTUCOFF_MODE::EventRecvPending);
    PChar->endCurrentEvent();
    if (PChar->animation == xi::Animation::Event)
    {
        PChar->animation = xi::Animation::None;
        PChar->updatemask |= UPDATE_HP;
    }
}

// A scroll read may end this menu. The target has to be the vendor that sold the scroll, or any
// shop NPC this module buys from. Regine's page is not closed here: option 0 opens it again, and
// csid 603 is aborted instead of finished.
auto shopMenuToClose(const CCharEntity* PChar, const uint32 shopNpc) -> bool
{
    if (PChar == nullptr || !PChar->isInEvent() || PChar->currentEvent == nullptr)
    {
        return false;
    }
    const auto* target = PChar->currentEvent->targetEntity;
    if (target == nullptr)
    {
        return false;
    }
    // Regine only. The same numbers in another zone are a different cutscene.
    const auto id = PChar->currentEvent->eventId;
    if (target->getName() == "Regine" && (id == 510 || id == 603))
    {
        return false;
    }
    // The vendor that sold this scroll. Another NPC's cutscene, even a shop NPC's quest, stays up.
    if (shopNpc != 0)
    {
        return target->id == shopNpc;
    }
    if (target->objtype != TYPE_NPC)
    {
        return false;
    }
    const auto& name = target->getName();
    for (const auto& vendor : shops::kVendors)
    {
        if (vendor.name != nullptr && name == vendor.name)
        {
            return true;
        }
    }
    return false;
}

// A spell scroll this character has not learned. Spell id + 4608 is the scroll (Cure is 4609).
// Job NM reads it after the merge. This job does not call addSpell. Off, nothing is kept for that.
auto keptScroll(CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (!smallPurseOn() || PChar == nullptr || PItem == nullptr)
    {
        return false;
    }
    const auto id = PItem->getID();
    if (id <= kScrollBase)
    {
        return false;
    }
    const auto name = lowerCase(PItem->getName());
    if (name.rfind("scroll_", 0) != 0)
    {
        return false;
    }
    const auto spellId = static_cast<uint16>(id - kScrollBase);
    if (spellId == 0 || spellId >= MAX_SPELL_ID)
    {
        return false;
    }
    const auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(spellId));
    if (PSpell == nullptr || PSpell->getSpellGroup() == xi::SpellGroup::Trust || PSpell->getSpellGroup() == xi::SpellGroup::Blue)
    {
        return false;
    }
    return charutils::hasSpell(PChar, spellId) == 0;
}

// A trip that bought nothing would otherwise start again on the next tick (shelf price, a missing
// item, a stuck walk, the shop cap). Five minutes if it walked, one minute if it never started.
void releaseShop(Bot& bot, const char* why)
{
    // The sell that just covered the scroll is not "the next trip". Its end arms the watch.
    // Any later trip that ends without buying that scroll drops the earmark.
    // Off: "stops shopping: bought", "sold", or "didn't buy". The sells count is logPreWageSell.
    // On: one sells line when anything sold, with (bought) / (didn't buy) and the caller's reason.
    // noteShopStop writes a stop first when the wage is off; a buy or a silent release writes it here.
    // A trip released before its first step never logged "goes shopping", so it logs no stop either.
    if (bot.shop && bot.shop->started && !bot.shop->stopLogged)
    {
        ShopLogFacts facts;
        facts.wageOn       = gilWageOn();
        facts.sold         = bot.shop->sold > 0 || bot.shop->earned > 0;
        facts.soldItems    = bot.shop->sold > 0;
        facts.spent        = bot.shop->spent > 0;
        facts.buyAttempted = bot.shop->count > 0 || bot.shop->next > 0;
        facts.source       = ShopLogSource::Release;
        facts.reason       = why;
        const auto choice  = shopLogChoice(facts);
        if (choice.sells)
        {
            if (choice.word.empty())
            {
                ShowInfoFmt("bots: {} sells {} items for {} gil at {}", bot.name, bot.shop->sold, bot.shop->earned, prettyName(bot.shop->npcName));
            }
            else
            {
                ShowInfoFmt("bots: {} sells {} items for {} gil at {} ({})", bot.name, bot.shop->sold, bot.shop->earned, prettyName(bot.shop->npcName),
                            choice.word);
            }
        }
        else
        {
            ShowInfoFmt("bots: {} stops shopping: {}", bot.name, choice.word);
        }
        bot.shop->stopLogged = true;
    }
    if (bot.shop)
    {
        // The next full bag gets its own window. A trip that ended is not a failed attempt.
        bot.wageReadyUntil = {};
        bot.wageAttemptAt  = {};
        if (bot.shop->wage)
        {
            bot.wageUntil = {};
        }
    }
    gWageSellers.erase(bot.charId);
    const bool fundMet = bot.shop && bot.shop->selling && bot.shop->fundGil != 0 && bot.coreFundItem != 0 && bot.coreFund == bot.shop->fundGil &&
                         bot.coreFundItem == bot.shop->fundItem;
    const bool started = bot.shop && bot.shop->started;
    endFreeRoute(bot.charId, "shop");
    // A fund sell that covered the scroll is not a dry trip, even when the purse was already there and nothing sold.
    // The buy starts on the next tick. Any other early trip that spent nothing waits, including one that
    // never took a step: otherwise shopSmallPurse builds the same trip on the next tick.
    if (bot.shop && (bot.shop->earlyBuy || bot.shop->smallPurse) && bot.shop->spent == 0 && bot.shop->earned == 0 && !fundMet)
    {
        waitEarly(bot, timer::now(), started ? std::chrono::minutes(5) : std::chrono::minutes(1));
    }
    // A GIL_WAGE sell that earned nothing would start again on the next stagger. The wait is
    // wageSellHoldUntil. shopSellAfter stays the "not worth it" clock. This does not move it,
    // so the scan stamp stays and a later worth scan can still clear that wait.
    if (bot.shop)
    {
        WageSellFail fail;
        fail.wage    = bot.shop->wage;
        fail.selling = bot.shop->selling;
        fail.started = started;
        fail.earned  = bot.shop->earned;
        fail.fundMet = fundMet;
        const auto plan = releaseHoldPlan(fail);
        if (plan.holdMin > 0)
        {
            const auto until = timer::now() + std::chrono::minutes(plan.holdMin);
            if (bot.wageSellHoldUntil < until)
            {
                bot.wageSellHoldUntil = until;
            }
        }
        if (plan.clearScan)
        {
            bot.shopSellScan = {};
        }
    }
    const bool keepsFund = bot.shop && sellloot::keepsEarmark(sellLootOn(), bot.shop->selling, bot.shop->fundGil);
    bot.shop = std::nullopt;
    if (fundMet)
    {
        bot.coreFundWatch = true;
    }
    else if (bot.coreFundWatch && !keepsFund)
    {
        clearCoreFund(bot);
    }
}

// The walk, the zone change, or standing at the NPC. The decision in shopForSupplies is not this.
void noteShopStart(Bot& bot, const timer::time_point tick)
{
    if (!bot.shop || bot.shop->started)
    {
        return;
    }
    bot.shop->started = true;
    ShowInfoFmt("bots: {} goes shopping at {} in {}", bot.name, prettyName(bot.shop->npcName), zoneLabel(bot.shop->zone));
    if ((bot.shop->earlyBuy || bot.shop->smallPurse) && bot.activity != Activity::None)
    {
        stopActivity(bot, tick, "small purse");
    }
}

void noteShopStop(Bot& bot, const char* why)
{
    // A trip that never walked still logs. The 90 minute cap and a party that moved before the first
    // step used to vanish here, then the same trip was built again on the next tick.
    // Off, this is "stops shopping: <why>" and releaseShop does not write a second line.
    // "meet" is the one keep line. This stop is silent.
    const bool held = why != nullptr && std::string_view(why) == "meet";
    if (healerSpellGoalsOn() && bot.shop && !bot.shop->selling && bot.shop->spent == 0 && why != nullptr && healergoal::walkFailed(why) &&
        std::any_of(bot.shop->line, bot.shop->line + bot.shop->count, [](const ShopBuy& want) { return want.item == healergoal::kScroll; }))
    {
        bot.goalRestUntil = timer::now() + std::chrono::milliseconds(healergoal::kRestMs);
    }
    if (why != nullptr && healergoal::walkFailed(why))
    {
        noteFreeRoadFailed(bot.charId);
        if (spellFundOn() && bot.shop && !bot.shop->selling && bot.shop->spent == 0 &&
            std::any_of(bot.shop->line, bot.shop->line + bot.shop->count, [](const ShopBuy& want) { return want.item == sleepfix::kSleepScroll; }))
        {
            bot.sleepRestUntil = timer::now() + std::chrono::milliseconds(healergoal::kRestMs);
        }
    }
    if (held && bot.shop)
    {
        bot.shop->stopLogged = true;
    }
    if (!gilWageOn())
    {
        if (bot.shop && !bot.shop->stopLogged)
        {
            ShopLogFacts facts;
            facts.source = ShopLogSource::NoteStop;
            facts.reason = why;
            const auto choice = shopLogChoice(facts);
            ShowInfoFmt("bots: {} stops shopping: {}", bot.name, choice.word);
            bot.shop->stopLogged = true;
        }
        releaseShop(bot);
        return;
    }
    const char* reason = why != nullptr && why[0] != '\0' ? why : "stopped";
    releaseShop(bot, reason);
}

// LoadChar rebuilds gil from the row. A buy whose row matched memory can still come back at the old amount
// if that write was not visible to the reload. The piece would be free. It is removed instead.
void settleCharge(Bot& bot, CCharEntity* PChar)
{
    if (PChar == nullptr || bot.paidN == 0)
    {
        return;
    }
    const auto now = timer::now();
    const auto gil = gilOf(PChar);
    // Newest first. A gil that matches the amount before one charge undoes that buy and every newer one.
    int undoFrom = -1;
    for (int i = static_cast<int>(bot.paidN) - 1; i >= 0; --i)
    {
        const auto& charge = bot.paid[static_cast<uint8>(i)];
        if (charge.item == 0 || charge.cost == 0 || charge.at == timer::time_point{} || now >= charge.at + std::chrono::minutes(3))
        {
            break;
        }
        if (gil == charge.gil + charge.cost)
        {
            undoFrom = i;
            break;
        }
    }
    if (undoFrom >= 0)
    {
        for (uint8 i = static_cast<uint8>(undoFrom); i < bot.paidN; ++i)
        {
            takeBack(PChar, bot.paid[i].item, bot.paid[i].qty, {});
            ShowInfoFmt("bots: {}'s purchase of {} did not keep the {}g across the zone", bot.name, itemLabel(bot.paid[i].item), bot.paid[i].cost);
        }
    }
    bot.paidN = 0;
}

void loadShopData()
{
    gByItem.clear();
    for (uint16 vendor = 0; vendor < std::size(shops::kVendors); ++vendor)
    {
        const auto& row = shops::kVendors[vendor];
        for (uint16 n = 0; n < row.count; ++n)
        {
            const auto offer = static_cast<uint16>(row.first + n);
            gByItem[shops::kOffers[offer].item].push_back(Shelf{ vendor, offer });
        }
    }
    ShowInfoFmt("bots: shops: {} vendors, {} offers", std::size(shops::kVendors), std::size(shops::kOffers));
}

namespace
{
auto vendorNoted() -> std::map<uint64_t, int64_t>&
{
    static std::map<uint64_t, int64_t> rows;
    return rows;
}

// Printed "no vendor" recently. Does not skip the next scan: the shelf may be reachable then.
auto vendorLogged() -> std::map<uint64_t, int64_t>&
{
    static std::map<uint64_t, int64_t> rows;
    return rows;
}

auto vendorKey(const uint32 charId, const uint16 item) -> uint64_t
{
    return (static_cast<uint64_t>(charId) << 16) | item;
}

auto nowSec() -> int64_t
{
    return std::chrono::duration_cast<std::chrono::seconds>(timer::now().time_since_epoch()).count();
}

auto rowBackedOff(const std::map<uint64_t, int64_t>& rows, const uint32 charId, const uint16 item) -> bool
{
    if (charId == 0 || item == 0)
    {
        return false;
    }
    const auto it = rows.find(vendorKey(charId, item));
    if (it == rows.end())
    {
        return false;
    }
    return vendorBackedOff(it->second, nowSec());
}

void noteRow(std::map<uint64_t, int64_t>& rows, const uint32 charId, const uint16 item)
{
    if (charId == 0 || item == 0)
    {
        return;
    }
    const auto now = nowSec();
    rows[vendorKey(charId, item)] = now;
    // Over the cap: expired rows, then the oldest notes, go. Not the whole table, or every bot logs again at once.
    trimVendorRows(rows, 4096, now);
}

// No shelf anywhere. The next shopForSupplies skips the scan for 6 hours.
auto wantBackedOff(const uint32 charId, const uint16 item) -> bool
{
    return rowBackedOff(vendorNoted(), charId, item);
}

void noteNoVendor(const uint32 charId, const uint16 item)
{
    noteRow(vendorNoted(), charId, item);
}

// The line was printed. The scan still runs, so a reachable shelf can be bought inside the 6 hours.
auto logBackedOff(const uint32 charId, const uint16 item) -> bool
{
    return rowBackedOff(vendorLogged(), charId, item);
}

void noteLogged(const uint32 charId, const uint16 item)
{
    noteRow(vendorLogged(), charId, item);
}

struct VendorRankSeen
{
    std::int64_t craft{};
    std::int64_t nation{};
    bool         known{};
};

auto vendorRanks() -> std::map<uint32, VendorRankSeen>&
{
    static std::map<uint32, VendorRankSeen> rows;
    return rows;
}

void clearVendorRows(const uint32 charId)
{
    const auto wipe = [&](std::map<uint64_t, int64_t>& rows)
    {
        const auto lo = static_cast<uint64_t>(charId) << 16;
        const auto hi = lo + 0x10000ull;
        for (auto it = rows.lower_bound(lo); it != rows.end() && it->first < hi;)
        {
            it = rows.erase(it);
        }
    };
    wipe(vendorNoted());
    wipe(vendorLogged());
}

// Same mix as the shop scan's rank hash. The nation word is all three conquest places.
auto vendorRankSig(const CCharEntity* PChar) -> VendorRankSeen
{
    VendorRankSeen sig;
    if (PChar == nullptr)
    {
        return sig;
    }
    uint32 hash = 2166136261u;
    for (const auto rank : PChar->RealSkills.rank)
    {
        hash ^= rank;
        hash *= 16777619u;
    }
    sig.craft  = static_cast<std::int64_t>(hash);
    // The buyer's place is in here. So is every nation's place: Banish comes back when that vendor's nation leaves third.
    sig.nation = nationRankWord(nationRank(0), nationRank(1), nationRank(2));
    sig.known  = true;
    return sig;
}
} // namespace

namespace
{

struct FoodPick
{
    uint16 id{};
    bool   unaffordable{};
};

// One note per bot per five minutes, so a supply pass that tries several shelves counts once.
void noteFoodUnaffordable(const Bot& bot)
{
    static std::unordered_map<uint32, timer::time_point> next;
    const auto now = timer::now();
    auto&      at  = next[bot.charId];
    if (at != timer::time_point{} && now < at)
    {
        return;
    }
    at = now + std::chrono::minutes(5);
    noteFoodSkipped();
}

auto foodForTrip(CCharEntity* PChar, const uint32 share) -> FoodPick
{
    FoodPick out;
    if (!foodOn() || PChar == nullptr || holdsTableFood(PChar))
    {
        return out;
    }
    const auto role  = food::roleOf(static_cast<uint8>(PChar->GetMJob()));
    const auto level = static_cast<uint8>(PChar->GetMLevel());
    std::array<food::Food, 8> sold{};
    std::size_t               n = 0;
    for (const auto& row : food::foodsFor(role))
    {
        if (!shopSells(row.id) || n >= sold.size())
        {
            continue;
        }
        sold[n] = row;
        ++n;
    }
    if (n == 0)
    {
        return out;
    }
    const auto pick = food::pickBuy(std::span<const food::Food>(sold.data(), n), level, share);
    if (pick.id == 0)
    {
        out.unaffordable = true;
        return out;
    }
    out.id = pick.id;
    return out;
}

// The best food this counter actually sells, priced the way the buy will charge. 0 when it sells none the share can pay.
auto foodThisVendor(CCharEntity* PChar, const shops::Vendor& vendor, const uint32 share) -> uint16
{
    if (!foodOn() || PChar == nullptr || holdsTableFood(PChar) || !openNow(vendor))
    {
        return 0;
    }
    const auto role  = food::roleOf(static_cast<uint8>(PChar->GetMJob()));
    const auto level = static_cast<uint8>(PChar->GetMLevel());
    std::array<food::Food, 8> here{};
    std::size_t               n = 0;
    for (const auto& item : food::foodsFor(role))
    {
        const auto* offer = offerOn(vendor, item.id);
        if (offer == nullptr || !rankOk(PChar, *offer) || offer->price == 0 || n >= here.size())
        {
            continue;
        }
        auto priced = item;
        priced.price = nationBuyPrice(PChar, vendor, offer->price);
        here[n]      = priced;
        ++n;
    }
    if (n == 0)
    {
        return 0;
    }
    return food::pickBuy(std::span<const food::Food>(here.data(), n), level, share).id;
}

// A food NPC in another zone must not steal a supply trip. The same counter, or an equal-or-cheaper
// one in this zone that still sells every line this trip would buy, may. The food is paid from what remains.
auto foodSameZone(CCharEntity* PChar, const int chosen, const std::vector<ShopBuy>& wants, const uint32 share) -> int
{
    if (PChar == nullptr || chosen < 0)
    {
        return chosen;
    }
    const auto  zone      = static_cast<uint16>(PChar->getZone());
    const auto& chosenRow = shops::kVendors[static_cast<uint16>(chosen)];
    if (chosenRow.zone != zone)
    {
        return chosen;
    }

    struct Bought
    {
        uint16 item{};
        uint16 qty{};
        uint32 pay{};
    };
    constexpr auto kTripLines = sizeof(ShopTrip::line) / sizeof(ShopTrip::line[0]);
    std::array<Bought, kTripLines> bought{};
    std::size_t                                    nBought = 0;
    uint32                                         left    = share;
    for (const auto& want : wants)
    {
        if (nBought >= bought.size())
        {
            break;
        }
        const auto* had = offerOn(chosenRow, want.item);
        if (had == nullptr || !rankOk(PChar, *had) || had->price == 0)
        {
            continue;
        }
        const auto pay = nationBuyPrice(PChar, chosenRow, had->price);
        if (pay == 0 || pay > left)
        {
            continue;
        }
        auto qty = want.qty;
        const auto affordable = static_cast<uint16>(left / pay);
        if (qty > affordable)
        {
            qty = affordable;
        }
        if (qty == 0)
        {
            continue;
        }
        bought[nBought] = Bought{ want.item, qty, pay };
        ++nBought;
        left -= static_cast<uint32>(static_cast<uint64>(pay) * qty);
    }
    if (nBought == 0)
    {
        return chosen;
    }

    int  best    = -1;
    int  nearest = 0;
    bool found   = false;
    for (uint16 vendor = 0; vendor < std::size(shops::kVendors); ++vendor)
    {
        const auto& row = shops::kVendors[vendor];
        if (row.zone != zone || pastShop(row.zone) || vendorUnreached(PChar, row) || !openNow(row))
        {
            continue;
        }
        std::array<food::ZoneLine, kTripLines> lines{};
        bool                                                   priced = true;
        for (std::size_t i = 0; i < nBought; ++i)
        {
            const auto* offer = offerOn(row, bought[i].item);
            uint32      other = 0;
            if (offer != nullptr && rankOk(PChar, *offer) && offer->price != 0)
            {
                other = nationBuyPrice(PChar, row, offer->price);
            }
            if (other == 0 || other > bought[i].pay)
            {
                priced = false;
                break;
            }
            lines[i] = food::ZoneLine{ bought[i].pay, other, bought[i].qty };
        }
        if (!priced)
        {
            continue;
        }
        const auto remain = food::sameZoneLeft(std::span<const food::ZoneLine>(lines.data(), nBought), share);
        if (!remain.has_value() || foodThisVendor(PChar, row, *remain) == 0)
        {
            continue;
        }
        const auto score = vendorScore(PChar, row);
        if (!found || score < nearest)
        {
            found   = true;
            best    = static_cast<int>(vendor);
            nearest = score;
        }
    }
    if (!found)
    {
        return chosen;
    }
    return best;
}

} // namespace

auto shopForSupplies(Bot& bot, CCharEntity* PChar, const std::vector<ShopBuy>& wants, uint16& unsold, const bool playerWant, const bool ownGil, const bool hereOnly, const bool early, const uint32 spendAtLeast) -> bool
{
    unsold = 0;
    if (shutOut(bot))
    {
        return false;
    }
    // playerWant is the PLAYER_ITEMS list. SHOPPING stays the gate for every other caller.
    // ownGil spends the bot's gil. The shop reserve stays in place for every other buy.
    // early is the small-purse buy: under 1000 gil the share does not cap it.
    // spendAtLeast is a floor under that budget: a fishing trip passes the bait money, a core scroll its counter price.
    if ((!shoppingOn() && !playerWant && !early) || PChar == nullptr || wants.empty() || bot.shop)
    {
        return false;
    }

    const bool poorPurse = smallPurseOn() && gilOf(PChar) < kOldReserve;
    uint32     budget    = budgetOf(PChar);
    if (early || (ownGil && poorPurse))
    {
        budget = earlySpend(PChar);
        // The fund sell stops on gil above the floor. That buy, and a purse under 1000, may spend it.
        // A direct buy at or above 1000 keeps SHOP_GIL_SHARE. The earmark spends only on the scroll it was raised for.
        dropStaleCoreFund(bot, PChar);
        const bool fundedItem = bot.coreFundItem != 0 && std::ranges::any_of(wants, [&](const ShopBuy& want) { return want.item == bot.coreFundItem; });
        const bool fundBuy    = fundedItem && bot.coreFund != 0 && spendAtLeast > 0 && spendAtLeast <= bot.coreFund;
        if (early && spendAtLeast > budget && gilAboveFloor(PChar) >= spendAtLeast && (poorPurse || fundBuy))
        {
            budget = gilAboveFloor(PChar);
        }
    }
    else if (ownGil)
    {
        budget = gilOf(PChar);
    }
    else if (spendAtLeast > budget)
    {
        budget = std::min(gilOf(PChar), spendAtLeast);
    }
    // The share, not a raised bait or tool budget, and not an own-gil or early buy.
    const bool shareTrip = !ownGil && !early && spendAtLeast == 0;
    if (budget == 0)
    {
        noteNoGil(bot);
        if (shareTrip)
        {
            const auto food = foodForTrip(PChar, budget);
            if (food.unaffordable)
            {
                noteFoodUnaffordable(bot);
            }
        }
        return false;
    }

    // An item with no shelf anywhere is not asked again for 6 hours.
    // A closed counter, and a shelf this bot cannot reach or pay for yet, is not this: that scan still runs.
    // A craft or nation rank change drops the note. The shelf that was closed may be open.
    const auto sig     = vendorRankSig(PChar);
    auto&      seen    = vendorRanks()[bot.charId];
    const bool changed = seen.known && vendorRankChanged(seen.craft, seen.nation, sig.craft, sig.nation);
    if (changed)
    {
        clearVendorRows(bot.charId);
    }
    seen        = sig;
    bool anyAsk = false;
    for (const auto& want : wants)
    {
        if (want.item != 0 && !vendorSkipOn(changed, wantBackedOff(bot.charId, want.item)))
        {
            anyAsk = true;
            break;
        }
    }
    if (!anyAsk)
    {
        return false;
    }

    std::vector<uint16> nobody;
    bool                anyClosed = false;
    int                 best      = -1;
    int                 covered   = 0;
    int                 score     = 0;
    uint32              cost      = 0;
    int                 closedAt  = -1;
    int                 closedScore = 0;

    for (uint16 vendor = 0; vendor < std::size(shops::kVendors); ++vendor)
    {
        const auto& row = shops::kVendors[vendor];
        if (pastShop(row.zone) || vendorUnreached(PChar, row) || (hereOnly && static_cast<uint16>(PChar->getZone()) != row.zone))
        {
            continue;
        }
        int         here = 0;
        uint32      sum  = 0;
        bool        ranked = false;
        for (const auto& want : wants)
        {
            const auto* offer = offerOn(row, want.item);
            if (offer == nullptr || !rankOk(PChar, *offer))
            {
                continue;
            }
            ranked = true;
            if (!openNow(row))
            {
                continue;
            }
            // An urgent buy spends the bot's own gil. A dearer copy at a nearer counter does not count when it cannot be paid for.
            // The counter adds nation fame on top of the list price. The list price would walk them there and then refuse.
            const auto pay = nationBuyPrice(PChar, row, offer->price);
            if ((ownGil || early) && pay > budget)
            {
                continue;
            }
            ++here;
            sum += pay;
        }
        if (!ranked)
        {
            continue;
        }
        const auto sc = vendorScore(PChar, row);
        if (!openNow(row))
        {
            anyClosed = true;
            if (closedAt < 0 || sc < closedScore)
            {
                closedAt    = vendor;
                closedScore = sc;
            }
            continue;
        }
        if (here == 0)
        {
            continue;
        }
        if (best < 0 || here > covered || (here == covered && (sc < score || (sc == score && sum < cost))))
        {
            best    = vendor;
            covered = here;
            score   = sc;
            cost    = sum;
        }
    }

    for (const auto& want : wants)
    {
        // Banish is not in the generated table. Sororo and Kususu stock it while their nation is not third.
        if (placeItem(want.item))
        {
            bool stocked = false;
            for (const auto& vendor : shops::kVendors)
            {
                if (!pastShop(vendor.zone) && placeOffer(vendor, want.item) != nullptr)
                {
                    stocked = true;
                    break;
                }
            }
            if (!stocked)
            {
                nobody.push_back(want.item);
            }
            continue;
        }
        const auto it = gByItem.find(want.item);
        if (it == gByItem.end())
        {
            nobody.push_back(want.item);
            continue;
        }
        bool sold = false;
        for (const auto& shelf : it->second)
        {
            if (!rankOk(PChar, shops::kOffers[shelf.offer]))
            {
                continue;
            }
            if (openNow(shops::kVendors[shelf.vendor]))
            {
                sold = true;
                break;
            }
        }
        if (!sold)
        {
            bool closedOnly = false;
            for (const auto& shelf : it->second)
            {
                if (rankOk(PChar, shops::kOffers[shelf.offer]))
                {
                    closedOnly = true;
                }
            }
            if (!closedOnly)
            {
                nobody.push_back(want.item);
            }
        }
    }

    uint32 unsoldCost = 0xFFFFFFFFu;
    for (const auto id : nobody)
    {
        const auto* PItem = xi::items::lookup(id);
        auto        price = PItem != nullptr ? PItem->getBasePrice() : 0xFFFFFFFFu;
        if (price == 0)
        {
            price = 0xFFFFFFFFu;
        }
        if (unsold == 0 || price < unsoldCost || (price == unsoldCost && id < unsold))
        {
            unsold     = id;
            unsoldCost = price;
        }
    }

    if (shareTrip && best >= 0)
    {
        const auto food = foodForTrip(PChar, budget);
        if (food.unaffordable)
        {
            noteFoodUnaffordable(bot);
        }
        else if (food.id != 0)
        {
            best = foodSameZone(PChar, best, wants, budget);
        }
    }

    if (best < 0)
    {
        if (anyClosed && nobody.empty())
        {
            const auto& shut = shops::kVendors[closedAt >= 0 ? closedAt : 0];
            ShowInfoFmt("bots: {} skips shopping: {} is closed", bot.name, prettyName(shut.name));
        }
        else
        {
            // nobody is an item with no rank-ok shelf. Back that off so it is not scanned again.
            // wants.front() still has a shelf that was unreached, closed out of this branch, or
            // too dear: log once, and let the next call buy it.
            uint16 id    = 0;
            bool   shelf = false;
            if (unsold != 0 && !wantBackedOff(bot.charId, unsold))
            {
                id    = unsold;
                shelf = true;
            }
            else
            {
                for (const auto cand : nobody)
                {
                    if (cand != 0 && !wantBackedOff(bot.charId, cand))
                    {
                        id    = cand;
                        shelf = true;
                        break;
                    }
                }
            }
            if (id == 0 && !wants.empty() && !logBackedOff(bot.charId, wants.front().item))
            {
                id = wants.front().item;
            }
            if (id == 0)
            {
                return false;
            }
            if (shelf)
            {
                noteNoVendor(bot.charId, id);
            }
            noteLogged(bot.charId, id);
            ShowInfoFmt("bots: {} skips shopping: no vendor for {}", bot.name, itemLabel(id));
        }
        return false;
    }

    // A free-time walk that found no path waits three minutes only when this vendor is in another zone.
    if (moveFreeOn() && timer::now() < bot.shopCrossAfter &&
        static_cast<uint16>(PChar->getZone()) != shops::kVendors[static_cast<uint16>(best)].zone)
    {
        return false;
    }
    // PARTY_SLEEP_FIX: everyone wants the same scroll at once. One walk to each town starts every few minutes.
    const auto sleepTrip = partySleepFixOn() && std::ranges::any_of(wants, [&](const ShopBuy& want)
                                                                    { return sleepfix::rankedItem(want.item) && placeOffer(shops::kVendors[best], want.item) != nullptr; });
    const bool sleepItem = std::ranges::any_of(wants, [](const ShopBuy& want) { return want.item == sleepfix::kSleepScroll; });
    if (sleepTrip && sleepItem)
    {
        const auto* offer = placeOffer(shops::kVendors[best], sleepfix::kSleepScroll);
        if (offer != nullptr && !sleepfix::covers(gilOf(PChar), nationBuyPrice(PChar, shops::kVendors[best], offer->price)))
        {
            return false;
        }
    }
    // A full bag would only find out at the counter, and take the turn with it.
    if (sleepTrip && freeRoom(PChar) <= 0)
    {
        return false;
    }
    if (sleepTrip && !sleepfix::buyTurn(sleepBuys(sleepItem), shops::kVendors[best].zone, partyLocalMs(timer::now())))
    {
        return false;
    }
    // HEALER_SPELL_GOALS: Cure II takes turns the same way, in a book of its own.
    const bool goalTrip = std::ranges::any_of(wants, [](const ShopBuy& want) { return healergoal::isGoal(healerSpellGoalsOn(), want.item); }) &&
                          cureIiOffer(shops::kVendors[best]) != nullptr;
    if (goalTrip && (freeRoom(PChar) <= 0 || !sleepfix::buyTurn(cureIiBuys(), shops::kVendors[best].zone, partyLocalMs(timer::now()))))
    {
        return false;
    }
    beginTrip(bot, PChar, static_cast<uint16>(best), false, timer::now());
    if (!bot.shop) // S415 R32: a leader's trip refused (leadHoldsShop)
    {
        return false;
    }
    if (sleepTrip)
    {
        sleepfix::noteBuy(sleepBuys(sleepItem), shops::kVendors[best].zone, partyLocalMs(timer::now()));
    }
    if (goalTrip)
    {
        sleepfix::noteBuy(cureIiBuys(), shops::kVendors[best].zone, partyLocalMs(timer::now()));
    }
    auto&       trip = *bot.shop;
    if (ownGil || early)
    {
        trip.budget = budget;
    }
    // The log line is only a purse under the old reserve. A 2400 gil early buy is not a small purse.
    if ((early || ownGil) && poorPurse)
    {
        trip.smallPurse = true;
    }
    if (early)
    {
        trip.earlyBuy = true;
    }
    const auto& row  = shops::kVendors[best];
    uint32      left = budget;
    for (const auto& want : wants)
    {
        if (trip.count >= std::size(trip.line))
        {
            break;
        }
        const auto* offer = offerOn(row, want.item);
        const auto  pay   = offer != nullptr ? nationBuyPrice(PChar, row, offer->price) : 0u;
        if (offer == nullptr || !rankOk(PChar, *offer) || offer->price == 0 || pay > left)
        {
            continue;
        }
        const auto* PItem = xi::items::lookup(want.item);
        auto        qty   = want.qty;
        if (PItem != nullptr)
        {
            qty = std::min<uint16>(qty, static_cast<uint16>(std::min<uint32>(PItem->getStackSize(), 99)));
        }
        const auto affordable = pay > 0 ? static_cast<uint16>(left / pay) : static_cast<uint16>(0);
        qty                    = std::min(qty, affordable);
        if (qty == 0)
        {
            continue;
        }
        trip.line[trip.count++] = ShopBuy{ want.item, qty };
        left -= static_cast<uint32>(static_cast<uint64>(pay) * qty);
    }
    if (shareTrip && trip.count > 0 && trip.count < std::size(trip.line))
    {
        const auto foodId = foodThisVendor(PChar, row, left);
        if (foodId != 0)
        {
            bool listed = false;
            for (uint8 slot = 0; slot < trip.count; ++slot)
            {
                if (trip.line[slot].item == foodId)
                {
                    listed = true;
                }
            }
            if (!listed)
            {
                const auto* offer = offerOn(row, foodId);
                uint32      pay   = 0;
                if (offer != nullptr)
                {
                    pay = nationBuyPrice(PChar, row, offer->price);
                }
                if (offer != nullptr && rankOk(PChar, *offer) && offer->price != 0 && pay != 0 && pay <= left)
                {
                    const auto stack = food::stackOf(foodId);
                    const auto qty   = food::buyQty(pay, left, stack);
                    const auto room  = static_cast<uint16>(std::size(trip.line) - trip.count);
                    const auto lines = food::foodLines(stack, qty, room);
                    for (uint16 i = 0; i < lines.count; ++i)
                    {
                        trip.line[trip.count++] = ShopBuy{ foodId, lines.each };
                    }
                    left -= static_cast<uint32>(static_cast<uint64>(pay) * lines.each * lines.count);
                }
            }
        }
    }
    if (trip.count == 0)
    {
        releaseShop(bot);
        noteNoGil(bot);
        return false;
    }
    return true;
}

// Only vendors the buy path uses: an item stocked only past the era would stall the supply plan at "no vendor".
auto shopSells(const uint16 itemId) -> bool
{
    const auto it = itemId != 0 ? gByItem.find(itemId) : gByItem.end();
    if (it != gByItem.end() &&
        std::ranges::any_of(it->second, [](const Shelf& shelf)
                            {
                                const auto& vendor = shops::kVendors[shelf.vendor];
                                return !pastShop(vendor.zone) && !vendorCutOff(vendor);
                            }))
    {
        return true;
    }
    if (!placeItem(itemId))
    {
        return false;
    }
    for (const auto& vendor : shops::kVendors)
    {
        if (!pastShop(vendor.zone) && placeOffer(vendor, itemId) != nullptr)
        {
            return true;
        }
    }
    return false;
}

// Same job, level, and race gate prepare uses. A fishing rod is not a weapon a job fights with.
auto wearHere(const CItemEquipment* PItem, const uint8 job, const uint8 level, const uint8 race) -> bool
{
    if (PItem == nullptr || job == 0)
    {
        return false;
    }
    return !PItem->hasFlag(xi::ItemFlag::GmOnly) && PItem->getReqLvl() <= level && PItem->getILvl() == 0 && PItem->getRemoveSlotId() == 0 &&
           (PItem->getJobs() & (1u << (job - 1))) != 0 && PItem->isEquippableByRace(race);
}

auto skillRank(const xi::SkillType* prefer, const uint8 count, const xi::SkillType skill) -> int
{
    for (uint8 i = 0; i < count; ++i)
    {
        if (prefer != nullptr && prefer[i] == skill)
        {
            return static_cast<int>(i);
        }
    }
    return static_cast<int>(count);
}

namespace
{

// Craft ranks change which guild shelf is open. Bots with the same ranks share a scan.
auto rankHash(const CCharEntity* PChar) -> uint32
{
    uint32 hash = 2166136261u;
    for (const auto rank : PChar->RealSkills.rank)
    {
        hash ^= rank;
        hash *= 16777619u;
    }
    return hash;
}

// Vendor zones, once. routeHopHeld is per character, so the shop cache key has to see which of these are held.
auto vendorZones() -> const std::vector<uint16>&
{
    static const auto zones = []()
    {
        std::set<uint16> seen;
        for (const auto& vendor : shops::kVendors)
        {
            seen.insert(vendor.zone);
        }
        return std::vector<uint16>(seen.begin(), seen.end());
    }();
    return zones;
}

// Fame and a settings reload change the counter price. Two bots with the same job must not share a scan.
// vendorUnreached also reads this character's hop hold, Regine's Flyers turn-in, and whether the purse covers a ferry fare.
// Paid rides are 100 gil. The silver-sea ticket is the other half of that fare check.
auto buyerKey(const CCharEntity* PChar) -> uint32
{
    uint32 hash = rankHash(PChar);
    const auto mix = [&](const uint32 value)
    {
        hash ^= value;
        hash *= 16777619u;
    };
    mix(PChar->profile.fame.Sandoria);
    mix(PChar->profile.fame.Bastok);
    mix(PChar->profile.fame.Windurst);
    mix(PChar->profile.fame.Norg);
    mix(charutils::hasKeyItem(PChar, xi::KeyItem::AirshipPassForKazham) ? 1u : 0u);
    mix(charutils::hasKeyItem(PChar, xi::KeyItem::BoardingPermit) ? 1u : 0u);
    mix(charutils::hasKeyItem(PChar, xi::KeyItem::FerryTicket) ? 1u : 0u);
    mix(charutils::hasKeyItem(PChar, xi::KeyItem::SilverSeaFerryTicket) ? 1u : 0u);
    mix(gilOf(const_cast<CCharEntity*>(PChar)) >= 100u ? 1u : 0u);
    mix(regineQuestTurnin(const_cast<CCharEntity*>(PChar)) ? 1u : 0u);
    const auto from = PChar->getZone();
    const auto tick = timer::now();
    for (const auto zone : vendorZones())
    {
        if (static_cast<xi::ZoneId>(zone) == from)
        {
            continue;
        }
        if (routeHopHeld(PChar->id, from, static_cast<xi::ZoneId>(zone), tick))
        {
            mix(zone);
        }
    }
    mix(static_cast<uint32>(settings::detail::generation.load(std::memory_order_relaxed)));
    return hash;
}

auto preferHash(const xi::SkillType* prefer, const uint8 count) -> uint32
{
    uint32 hash = count;
    if (prefer == nullptr)
    {
        return hash;
    }
    for (uint8 i = 0; i < count; ++i)
    {
        hash ^= static_cast<uint32>(prefer[i]);
        hash *= 16777619u;
    }
    return hash;
}

// Hour and weekday openNow uses. A cached guild answer must not outlive the hour it was scanned in.
auto shopVana() -> uint16
{
    const auto now = vanadiel_time::now();
    return static_cast<uint16>(vanadiel_time::get_hour(now) | (vanadiel_time::get_weekday(now) << 8));
}

template <typename Value>
struct ShopHit
{
    timer::time_point at{};
    uint16            vana{};
    Value             value{};
};

// Drop answers older than `life`, or from another Vana'diel hour. One sweep serves every lookup for half a minute.
template <typename Key, typename Value>
auto recallShop(std::map<Key, ShopHit<Value>>& held, const Key& key, const timer::duration life) -> std::optional<Value>
{
    const auto now  = timer::now();
    const auto vana = shopVana();
    static timer::time_point swept{};
    if (swept == timer::time_point{} || now >= swept + std::chrono::seconds(30))
    {
        swept = now;
        std::erase_if(held, [&](const auto& row) { return now >= row.second.at + life || row.second.vana != vana; });
    }
    const auto it = held.find(key);
    if (it == held.end() || now >= it->second.at + life || it->second.vana != vana)
    {
        if (it != held.end())
        {
            held.erase(it);
        }
        return std::nullopt;
    }
    return it->second.value;
}

template <typename Key, typename Value>
void storeShop(std::map<Key, ShopHit<Value>>& held, const Key& key, Value value)
{
    held.insert_or_assign(key, ShopHit<Value>{ timer::now(), shopVana(), std::move(value) });
}

// job, level, and zone, plus the inputs that would pick a different item: race, nation, gil, skill
// order, and whether the buy has to be in this zone. Position only breaks an equal price, so two
// bots in the same zone can share. A guild that opens or closes is seen when the Vana'diel hour changes.
struct WeaponKey
{
    uint8  job{};
    uint8  level{};
    uint8  race{};
    uint8  nation{};
    uint16 zone{};
    uint8  here{};
    uint32 prefer{};
    uint32 cap{};
    uint32 ranks{};

    auto operator<(const WeaponKey& other) const -> bool
    {
        if (job != other.job)
        {
            return job < other.job;
        }
        if (level != other.level)
        {
            return level < other.level;
        }
        if (race != other.race)
        {
            return race < other.race;
        }
        if (nation != other.nation)
        {
            return nation < other.nation;
        }
        if (zone != other.zone)
        {
            return zone < other.zone;
        }
        if (here != other.here)
        {
            return here < other.here;
        }
        if (prefer != other.prefer)
        {
            return prefer < other.prefer;
        }
        if (cap != other.cap)
        {
            return cap < other.cap;
        }
        return ranks < other.ranks;
    }
};

// The cheapest piece for each armour slot, at any gil. The caller drops what this purse cannot pay.
// An empty slot is that caller's, not part of the key, so one scan serves every bot in the zone.
struct ArmourKey
{
    uint8  job{};
    uint8  level{};
    uint8  race{};
    uint8  nation{};
    uint16 zone{};
    uint32 ranks{};

    auto operator<(const ArmourKey& other) const -> bool
    {
        if (job != other.job)
        {
            return job < other.job;
        }
        if (level != other.level)
        {
            return level < other.level;
        }
        if (race != other.race)
        {
            return race < other.race;
        }
        if (nation != other.nation)
        {
            return nation < other.nation;
        }
        if (zone != other.zone)
        {
            return zone < other.zone;
        }
        return ranks < other.ranks;
    }
};

struct ArmourPick
{
    std::array<uint16, 6> item{};
    std::array<uint32, 6> price{};
};

constexpr std::array<SLOTTYPE, 6> kArmourSlots = { SLOT_HEAD, SLOT_BODY, SLOT_HANDS, SLOT_LEGS, SLOT_FEET, SLOT_WAIST };

} // namespace

// Best cheap weapon: preferred skill, then this zone, then the home nation, then damage per delay.
// A lower price, then the nearer counter, breaks a tie. A slightly stronger weapon in another nation does not win.
// The same job, level, and zone (and the same purse, race, and nation) reuse one answer for a minute,
// and only inside the Vana'diel hour it was scanned.
auto shopCheapWeapon(CCharEntity* PChar, const uint8 job, const uint8 level, const xi::SkillType* prefer, const uint8 preferCount, const uint32 cap, const bool hereOnly) -> WeaponOffer
{
    tickprof::Span span(tickprof::Part::Gear);
    if (PChar == nullptr || job == 0)
    {
        return { 0, "no vendor" };
    }
    // cap 0 is what they may spend. A larger cap asks whether a weapon exists at that price, above the purse.
    const auto gil        = cap != 0 ? cap : spendCap(PChar);
    const auto race       = PChar->look.race;
    const WeaponKey key{ job, level, race, static_cast<uint8>(PChar->profile.nation), static_cast<uint16>(PChar->getZone()),
                         static_cast<uint8>(hereOnly ? 1 : 0), preferHash(prefer, preferCount), gil, buyerKey(PChar) };
    static std::map<WeaponKey, ShopHit<WeaponOffer>> held;
    if (const auto hit = recallShop(held, key, std::chrono::minutes(1)))
    {
        return *hit;
    }
    uint16     bestItem   = 0;
    int        bestRank   = 100;
    int        bestTier   = 100;
    int32      bestScore  = -1;
    uint32     bestPrice  = 0xFFFFFFFFu;
    int        bestVendor = 100000000;
    bool       any        = false;
    bool       anyOpen    = false;
    for (const auto& [itemId, shelves] : gByItem)
    {
        const auto* PWeapon = xi::items::lookup<CItemWeapon>(itemId);
        if (PWeapon == nullptr || PWeapon->getDelay() == 0 || (PWeapon->getEquipSlotId() & (1u << SLOT_MAIN)) == 0 || PWeapon->getSkillType() == xi::SkillType::Fishing ||
            !wearHere(PWeapon, job, level, race))
        {
            continue;
        }
        const auto rank  = skillRank(prefer, preferCount, PWeapon->getSkillType());
        const auto score = static_cast<int32>(PWeapon->getDamage() * 100000 / PWeapon->getDelay());
        for (const auto& shelf : shelves)
        {
            const auto& vendor = shops::kVendors[shelf.vendor];
            const auto& offer  = shops::kOffers[shelf.offer];
            if (pastShop(vendor.zone) || vendorUnreached(PChar, vendor) || (hereOnly && static_cast<uint16>(PChar->getZone()) != vendor.zone))
            {
                continue;
            }
            if (!rankOk(PChar, offer) || offer.price == 0)
            {
                continue;
            }
            any = true;
            if (!openNow(vendor))
            {
                continue;
            }
            anyOpen = true;
            // The counter price, fame and SHOP_PRICE included. The list price would pick a weapon the purse cannot pay.
            const auto pay = nationBuyPrice(PChar, vendor, offer.price);
            if (pay == 0 || pay > gil)
            {
                continue;
            }
            const auto tier  = vendorTier(PChar, vendor);
            const auto where = vendorScore(PChar, vendor);
            const bool better = bestItem == 0 || rank < bestRank ||
                                (rank == bestRank && (tier < bestTier ||
                                  (tier == bestTier && (score > bestScore || (score == bestScore && (pay < bestPrice || (pay == bestPrice && where < bestVendor)))))));
            if (better)
            {
                bestItem   = itemId;
                bestRank   = rank;
                bestTier   = tier;
                bestScore  = score;
                bestPrice  = pay;
                bestVendor = where;
            }
        }
    }
    WeaponOffer result{ 0, "no gil" };
    if (bestItem != 0)
    {
        result = { bestItem, nullptr };
    }
    else if (!any)
    {
        result = { 0, "no vendor" };
    }
    else if (!anyOpen)
    {
        result = { 0, "vendor closed" };
    }
    storeShop(held, key, result);
    return result;
}

// Cheapest armour a vendor sells for each body slot, ignoring the purse and which slots are full.
// One answer per job, level, and zone for a minute. A broke bot and a bot who can pay share it.
auto armourPick(CCharEntity* PChar) -> ArmourPick
{
    ArmourPick pick{};
    if (PChar == nullptr)
    {
        return pick;
    }
    const auto job   = static_cast<uint8>(PChar->GetMJob());
    const auto level = PChar->GetMLevel();
    const auto race  = PChar->look.race;
    if (job == 0)
    {
        return pick;
    }
    const ArmourKey key{ job, level, race, static_cast<uint8>(PChar->profile.nation), static_cast<uint16>(PChar->getZone()), buyerKey(PChar) };
    static std::map<ArmourKey, ShopHit<ArmourPick>> held;
    if (const auto hit = recallShop(held, key, std::chrono::minutes(1)))
    {
        return *hit;
    }
    {
        for (std::size_t index = 0; index < kArmourSlots.size(); ++index)
        {
            const auto slot      = kArmourSlots[index];
            uint16     bestId    = 0;
            uint32     bestPrice = 0xFFFFFFFFu;
            int        bestWhere = 100000000;
            for (const auto& [itemId, shelves] : gByItem)
            {
                const auto* PEquip = xi::items::lookup<CItemEquipment>(itemId);
                if (PEquip == nullptr || dynamic_cast<const CItemWeapon*>(PEquip) != nullptr || (PEquip->getEquipSlotId() & (1u << slot)) == 0 ||
                    !wearHere(PEquip, job, level, race))
                {
                    continue;
                }
                for (const auto& shelf : shelves)
                {
                    const auto& vendor = shops::kVendors[shelf.vendor];
                    const auto& offer  = shops::kOffers[shelf.offer];
                    if (pastShop(vendor.zone) || vendorUnreached(PChar, vendor) || !openNow(vendor) || !rankOk(PChar, offer) || offer.price == 0)
                    {
                        continue;
                    }
                    const auto pay   = nationBuyPrice(PChar, vendor, offer.price);
                    const auto where = vendorScore(PChar, vendor);
                    if (pay == 0)
                    {
                        continue;
                    }
                    if (bestId == 0 || pay < bestPrice || (pay == bestPrice && where < bestWhere))
                    {
                        bestId    = itemId;
                        bestPrice = pay;
                        bestWhere = where;
                    }
                }
            }
            pick.item[index]  = bestId;
            pick.price[index] = bestId != 0 ? bestPrice : 0;
        }
        storeShop(held, key, pick);
    }
    return pick;
}

// Cheapest armour a vendor sells for each empty body slot. One trip buys what a single vendor covers.
// The scan ignores the purse and which slots are already full: the cheapest piece is the same for
// every bot of this job, level, and zone, and a purse that cannot pay that price cannot pay any.
auto shopCheapArmour(CCharEntity* PChar) -> std::vector<ShopBuy>
{
    tickprof::Span span(tickprof::Part::Gear);
    std::vector<ShopBuy> wants;
    if (PChar == nullptr)
    {
        return wants;
    }
    const auto gil = spendCap(PChar);
    if (gil == 0 || static_cast<uint8>(PChar->GetMJob()) == 0)
    {
        return wants;
    }
    const auto pick = armourPick(PChar);
    for (std::size_t index = 0; index < kArmourSlots.size(); ++index)
    {
        if (PChar->getEquip(kArmourSlots[index]) != nullptr)
        {
            continue;
        }
        if (pick.item[index] != 0 && pick.price[index] != 0 && pick.price[index] <= gil)
        {
            wants.push_back(ShopBuy{ pick.item[index], 1 });
        }
    }
    return wants;
}

auto shopGilBudget(CCharEntity* PChar) -> uint32
{
    return budgetOf(PChar);
}

auto cheapestShelf(CCharEntity* PChar, const uint16 itemId, uint32& price, uint16& zone, bool& open) -> bool
{
    price = 0;
    zone  = 0;
    open  = false;
    if (PChar == nullptr || itemId == 0)
    {
        return false;
    }

    bool found     = false;
    bool foundOpen = false;
    int  bestScore = 0;
    // Same counter price supplyShelf returns (fame and SHOP_PRICE). The list price sent a bot to a shelf it could not pay.
    const auto take = [&](const shops::Vendor& vendor, const shops::Offer& offer)
    {
        if (pastShop(vendor.zone) || vendorUnreached(PChar, vendor) || !rankOk(PChar, offer) || offer.price == 0)
        {
            return;
        }
        const bool now = openNow(vendor);
        if (foundOpen && !now)
        {
            return;
        }
        const auto pay   = nationBuyPrice(PChar, vendor, offer.price);
        const auto score = vendorScore(PChar, vendor);
        if (pay == 0)
        {
            return;
        }
        const bool better = !found || (now && !foundOpen) || (now == foundOpen && (pay < price || (pay == price && score < bestScore)));
        if (!better)
        {
            return;
        }
        found     = true;
        foundOpen = now;
        price     = pay;
        zone      = vendor.zone;
        open      = now;
        bestScore = score;
    };

    // Banish is conquest place 2, so it is not in the generated table. Sororo and Kususu stock it while not third.
    if (placeItem(itemId))
    {
        for (const auto& vendor : shops::kVendors)
        {
            if (const auto* offer = placeOffer(vendor, itemId); offer != nullptr)
            {
                take(vendor, *offer);
            }
        }
        return found;
    }

    const auto it = gByItem.find(itemId);
    if (it == gByItem.end())
    {
        return false;
    }
    for (const auto& shelf : it->second)
    {
        take(shops::kVendors[shelf.vendor], shops::kOffers[shelf.offer]);
    }
    return found;
}

// Same vendor shopForSupplies picks for a single item: lowest vendorScore among open shelves, then the lower price.
// A price of 0 is kept so the caller can reject it; shopForSupplies would select that vendor and then buy nothing.
auto supplyShelf(CCharEntity* PChar, const uint16 itemId, uint32& price, uint16& zone, const bool hereOnly) -> bool
{
    price = 0;
    zone  = 0;
    if (PChar == nullptr || itemId == 0)
    {
        return false;
    }

    bool   found     = false;
    int    bestScore = 0;
    uint32 bestPrice = 0;
    uint16 bestZone  = 0;
    if (placeItem(itemId))
    {
        for (const auto& row : shops::kVendors)
        {
            const auto* offer = placeOffer(row, itemId);
            if (offer == nullptr || pastShop(row.zone) || vendorUnreached(PChar, row) || !openNow(row))
            {
                continue;
            }
            if (hereOnly && static_cast<uint16>(PChar->getZone()) != row.zone)
            {
                continue;
            }
            const auto score = vendorScore(PChar, row);
            const auto pay   = nationBuyPrice(PChar, row, offer->price);
            if (!found || score < bestScore || (score == bestScore && pay < bestPrice))
            {
                found     = true;
                bestScore = score;
                bestPrice = pay;
                bestZone  = row.zone;
            }
        }
        if (!found)
        {
            return false;
        }
        price = bestPrice;
        zone  = bestZone;
        return true;
    }
    for (uint16 vendor = 0; vendor < std::size(shops::kVendors); ++vendor)
    {
        const auto& row   = shops::kVendors[vendor];
        const auto* offer = offerOn(row, itemId);
        if (pastShop(row.zone) || vendorUnreached(PChar, row) || offer == nullptr || !rankOk(PChar, *offer) || !openNow(row))
        {
            continue;
        }
        if (hereOnly && static_cast<uint16>(PChar->getZone()) != row.zone)
        {
            continue;
        }
        const auto score = vendorScore(PChar, row);
        const auto pay   = nationBuyPrice(PChar, row, offer->price);
        if (!found || score < bestScore || (score == bestScore && pay < bestPrice))
        {
            found     = true;
            bestScore = score;
            bestPrice = pay;
            bestZone  = row.zone;
        }
    }
    if (!found)
    {
        return false;
    }
    price = bestPrice;
    zone  = bestZone;
    return true;
}

// Cheapest open offer. hereOnly keeps a party in the town it is already standing in.
auto openPrice(CCharEntity* PChar, const uint16 itemId, const bool hereOnly) -> uint32
{
    if (PChar == nullptr || itemId == 0)
    {
        return 0;
    }
    // Banish is not in the generated table. The lookup miss must not skip Sororo and Kususu.
    const auto it = gByItem.find(itemId);
    if (it == gByItem.end() && !placeItem(itemId))
    {
        return 0;
    }
    uint32 best = 0;
    if (it != gByItem.end())
    {
        for (const auto& shelf : it->second)
        {
            const auto& vendor = shops::kVendors[shelf.vendor];
            const auto& offer  = shops::kOffers[shelf.offer];
            if (pastShop(vendor.zone) || vendorUnreached(PChar, vendor) || (hereOnly && static_cast<uint16>(PChar->getZone()) != vendor.zone))
            {
                continue;
            }
            if (!openNow(vendor) || !rankOk(PChar, offer) || offer.price == 0)
            {
                continue;
            }
            const auto pay = nationBuyPrice(PChar, vendor, offer.price);
            if (best == 0 || pay < best)
            {
                best = pay;
            }
        }
    }
    if (placeItem(itemId))
    {
        for (const auto& vendor : shops::kVendors)
        {
            const auto* offer = placeOffer(vendor, itemId);
            if (offer == nullptr || pastShop(vendor.zone) || vendorUnreached(PChar, vendor) || !openNow(vendor))
            {
                continue;
            }
            if (hereOnly && static_cast<uint16>(PChar->getZone()) != vendor.zone)
            {
                continue;
            }
            const auto pay = nationBuyPrice(PChar, vendor, offer->price);
            if (best == 0 || pay < best)
            {
                best = pay;
            }
        }
    }
    return best;
}

// Main hand, or a weapon already in the bag that this job can wear. MNK and PUP count as ready.
auto holdsMainWeapon(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || mainWeaponReady(PChar))
    {
        return PChar != nullptr && mainWeaponReady(PChar);
    }
    const auto job   = static_cast<uint8>(PChar->GetMJob());
    const auto level = PChar->GetMLevel();
    const auto race  = PChar->look.race;
    auto*      PBag  = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return false;
    }
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem   = PBag->GetItem(slot);
        const auto* PWeapon = PItem != nullptr ? dynamic_cast<const CItemWeapon*>(PItem) : nullptr;
        if (PWeapon != nullptr && PWeapon->getDelay() != 0 && (PWeapon->getEquipSlotId() & (1u << SLOT_MAIN)) != 0 &&
            PWeapon->getSkillType() != xi::SkillType::Fishing && wearHere(PWeapon, job, level, race))
        {
            return true;
        }
    }
    return false;
}

// One core scroll. WHM buys Cure before Dia and Banish. BLM buys Stone before the next elemental.
// RDM buys the cheaper of Cure and Dia. Any other casting job buys its first spell and then stops.
struct CoreScroll
{
    uint16 spell{};
    uint16 item{};
    uint32 price{}; // what the counter charges, not the list price
    uint16 zone{};
    bool   unread{}; // in the bag and not learned. Read it before another scroll or a piece of gear.
};

auto learnsScrolls(const xi::Job job) -> bool
{
    switch (job)
    {
        case xi::Job::WHM:
        case xi::Job::BLM:
        case xi::Job::RDM:
        case xi::Job::PLD:
        case xi::Job::DRK:
        case xi::Job::BRD:
        case xi::Job::SMN:
        case xi::Job::NIN:
        case xi::Job::SCH:
        case xi::Job::GEO:
        case xi::Job::RUN:
            return true;
        default:
            return false;
    }
}

auto castReady(CCharEntity* PChar, const uint16 spellId) -> bool
{
    auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(spellId));
    if (PChar == nullptr || PSpell == nullptr || PSpell->getSpellGroup() == xi::SpellGroup::Trust ||
        PSpell->getSpellGroup() == xi::SpellGroup::Blue)
    {
        return false;
    }
    const auto req = PSpell->getJob(PChar->GetMJob());
    return req > 0 && req <= PChar->GetMLevel();
}

// readScroll's filters. Defined in bot_ai.cpp.
auto jobCanCast(CCharEntity* PChar, CSpell* PSpell) -> bool;
auto scrollSkipped(const Bot& bot, uint16 item, timer::time_point tick) -> bool;

// The shop scroll, or charCreate's exclusive starter scroll (Cure EX, Dia EX, Stone EX).
// A refused EX, or one this job cannot cast, does not count, so the shop scroll can still be bought.
auto scrollInBag(Bot& bot, CCharEntity* PChar, const uint16 spellId, const timer::time_point tick) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (charutils::getItemCount(PChar, static_cast<uint16>(spellId + kScrollBase)) > 0)
    {
        return true;
    }
    const auto ex = starterScrollItem(spellId);
    if (ex == 0 || charutils::getItemCount(PChar, ex) == 0 || scrollSkipped(bot, ex, tick))
    {
        return false;
    }
    auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(spellId));
    return PSpell != nullptr && jobCanCast(PChar, PSpell);
}

// Known, or a scroll already in the bag that readScroll will still use.
auto scrollHeld(Bot& bot, CCharEntity* PChar, const uint16 spellId, const timer::time_point tick) -> bool
{
    return PChar != nullptr && (charutils::hasSpell(PChar, spellId) != 0 || scrollInBag(bot, PChar, spellId, tick));
}

// False when readScroll will not use this scroll right now: a citizen, natural magic off, the job cannot cast it, or a refused read is still skipped.
// A refused EX is skipped on its own item id. That does not veto a shop scroll of the same spell.
auto willReadScroll(Bot& bot, CCharEntity* PChar, const uint16 spellId, const timer::time_point tick) -> bool
{
    if (!naturalMagicOn() || PChar == nullptr || bot.citizen)
    {
        return false;
    }
    auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(spellId));
    if (PSpell == nullptr || !jobCanCast(PChar, PSpell))
    {
        return false;
    }
    const auto shop = static_cast<uint16>(spellId + kScrollBase);
    if (scrollSkipped(bot, shop, tick))
    {
        return false;
    }
    const auto ex = starterScrollItem(spellId);
    if (ex != 0 && (scrollSkipped(bot, ex, tick) || !jobCanCast(PChar, PSpell)))
    {
        // The EX is not a scroll we will read. The shop scroll still is, once it is in the bag.
        return charutils::getItemCount(PChar, shop) > 0;
    }
    return true;
}

// In the bag and still owed. A temporary skip makes willReadScroll false, and that skip does not unblock the next buy.
// A permanent refusal does: a citizen, natural magic off, or a job that cannot cast it.
auto coreReadOwed(Bot& bot, CCharEntity* PChar, const uint16 spellId, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || !castReady(PChar, spellId) || charutils::hasSpell(PChar, spellId) != 0)
    {
        return false;
    }
    if (charutils::getItemCount(PChar, static_cast<uint16>(spellId + kScrollBase)) == 0)
    {
        return false;
    }
    if (willReadScroll(bot, PChar, spellId, tick))
    {
        return true;
    }
    if (bot.citizen || !naturalMagicOn())
    {
        return false;
    }
    auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(spellId));
    return PSpell != nullptr && jobCanCast(PChar, PSpell);
}

// A core scroll in the bag that is still owed. A temporary refusal keeps it owed. A permanent one does not gate the next buy.
auto unreadCore(Bot& bot, CCharEntity* PChar, const std::initializer_list<uint16> spells, const timer::time_point tick) -> uint16
{
    if (PChar == nullptr)
    {
        return 0;
    }
    for (const auto spellId : spells)
    {
        if (coreReadOwed(bot, PChar, spellId, tick))
        {
            return spellId;
        }
        // charCreate's EX starter scroll (shop scroll handled above) that readScroll will still use.
        if (castReady(PChar, spellId) && charutils::hasSpell(PChar, spellId) == 0 && willReadScroll(bot, PChar, spellId, tick) &&
            scrollInBag(bot, PChar, spellId, tick))
        {
            return spellId;
        }
    }
    return 0;
}

// Natural magic is off, and a core scroll is already in the bag. It will not be read, so it is not a reason to buy the next one.
// scrollInBag applies the same EX refusal: a skipped starter scroll does not block the shop scroll.
auto magicOffHolding(Bot& bot, CCharEntity* PChar, const std::initializer_list<uint16> spells, const timer::time_point tick) -> bool
{
    if (naturalMagicOn() || PChar == nullptr)
    {
        return false;
    }
    for (const auto spellId : spells)
    {
        if (!castReady(PChar, spellId) || charutils::hasSpell(PChar, spellId) != 0)
        {
            continue;
        }
        if (scrollInBag(bot, PChar, spellId, tick))
        {
            return true;
        }
    }
    return false;
}

auto heldUnread(const uint16 spellId) -> CoreScroll
{
    CoreScroll out;
    out.spell  = spellId;
    out.item   = static_cast<uint16>(spellId + kScrollBase);
    out.unread = true;
    return out;
}

auto priceScroll(CCharEntity* PChar, const uint16 spellId, const bool hereOnly) -> CoreScroll
{
    CoreScroll out;
    out.spell = spellId;
    out.item  = static_cast<uint16>(spellId + kScrollBase);
    if (!supplyShelf(PChar, out.item, out.price, out.zone, hereOnly) || out.price == 0)
    {
        // Still owed. Spell 0 is "nothing to buy" (known, or this job has no core scroll). A closed
        // counter used to look the same, and the earmark was dropped while the spell was unlearned.
        out.price = 0;
        out.zone  = 0;
        return out;
    }
    return out;
}

// The one shop scroll a job other than WHM, BLM, or RDM buys: lowest level requirement, then lowest id.
auto firstShopSpell(CCharEntity* PChar) -> uint16
{
    if (PChar == nullptr)
    {
        return 0;
    }
    // The answer depends only on the job and the shop table, which do not change during a boot.
    // A fund check must not walk every spell id on every tick.
    const auto job  = PChar->GetMJob();
    const auto slot = static_cast<uint8>(job);
    static uint16 cached[256]{};
    static uint8  ready[256]{};
    if (ready[slot] != 0)
    {
        return cached[slot];
    }
    uint16     firstId  = 0;
    uint8      firstReq = 255;
    for (uint16 id = 1; id < MAX_SPELL_ID; ++id)
    {
        auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(id));
        if (PSpell == nullptr || PSpell->getSpellGroup() == xi::SpellGroup::Trust || PSpell->getSpellGroup() == xi::SpellGroup::Blue)
        {
            continue;
        }
        const auto req = PSpell->getJob(job);
        // 0 is "this job cannot learn it". 255 is unused. Neither is worth a shop lookup.
        if (req == 0 || req == 255 || sleepfix::rankedItem(static_cast<uint16>(id + kScrollBase)) || !shopSells(static_cast<uint16>(id + kScrollBase)))
        {
            continue;
        }
        if (firstId == 0 || req < firstReq || (req == firstReq && id < firstId))
        {
            firstReq = req;
            firstId  = id;
        }
    }
    cached[slot] = firstId;
    ready[slot]  = 1;
    return firstId;
}

// The one core scroll to buy now. Home nation wins inside supplyShelf (vendor score), then the lower counter price.
// WHM: Cure, then the cheaper of Dia and Banish. BLM: Stone, then the next elemental. RDM: the cheaper of Cure and Dia.
// Any other casting job: its first spell only.
auto chooseCore(Bot& bot, CCharEntity* PChar, const bool hereOnly, const timer::time_point tick) -> CoreScroll
{
    if (PChar == nullptr || !learnsScrolls(PChar->GetMJob()))
    {
        return {};
    }
    const auto job = PChar->GetMJob();
    // PARTY_SLEEP_FIX: Sleep, when this job's level casts it and a counter sells it today. Spell 0: not owed, and nothing waits for it.
    const auto sleepCore = [&]() -> CoreScroll
    {
        if (!partySleepFixOn() || !castReady(PChar, sleepfix::kSleep) || scrollHeld(bot, PChar, sleepfix::kSleep, tick) ||
            wantBackedOff(bot.charId, sleepfix::kSleepScroll) || tick < bot.sleepRestUntil)
        {
            return {};
        }
        const auto priced = priceScroll(PChar, sleepfix::kSleep, hereOnly);
        return priced.price != 0 && priced.zone != 0 ? priced : CoreScroll{};
    };
    if (partySleepFixOn() && (job == xi::Job::BLM || job == xi::Job::RDM) && coreReadOwed(bot, PChar, sleepfix::kSleep, tick))
    {
        return heldUnread(sleepfix::kSleep);
    }
    // HEALER_SPELL_GOALS: Cure II, right after Cure. Spell 0: not owed, or no counter sells it today.
    const bool goalJob = healergoal::wants(healerSpellGoalsOn(), static_cast<uint8>(job));
    const auto goalCore = [&]() -> CoreScroll
    {
        if (!goalJob || tick < bot.goalRestUntil || !castReady(PChar, healergoal::kCureIi) || scrollHeld(bot, PChar, healergoal::kCureIi, tick))
        {
            return {};
        }
        const auto priced = priceScroll(PChar, healergoal::kCureIi, hereOnly);
        return priced.price != 0 && priced.zone != 0 ? priced : CoreScroll{};
    };
    if (goalJob && coreReadOwed(bot, PChar, healergoal::kCureIi, tick))
    {
        return heldUnread(healergoal::kCureIi);
    }
    // A missing counter is not a price. The cheaper-of loops skip it and remember the spell.
    CoreScroll unshelved{};
    auto       take = [&](const uint16 spellId) -> CoreScroll
    {
        if (!castReady(PChar, spellId) || scrollHeld(bot, PChar, spellId, tick))
        {
            return {};
        }
        auto priced = priceScroll(PChar, spellId, hereOnly);
        if (priced.spell == 0 || priced.price == 0 || priced.zone == 0)
        {
            if (unshelved.spell == 0 && priced.spell != 0)
            {
                unshelved = priced;
            }
            return {};
        }
        return priced;
    };

    if (job == xi::Job::WHM)
    {
        constexpr uint16 kCure   = 1;
        constexpr uint16 kDia    = 23;
        constexpr uint16 kBanish = 28;
        if (const auto waiting = unreadCore(bot, PChar, { kCure, kDia, kBanish }, tick))
        {
            return heldUnread(waiting);
        }
        if (magicOffHolding(bot, PChar, { kCure, kDia, kBanish }, tick))
        {
            return {};
        }
        if (castReady(PChar, kCure) && !scrollHeld(bot, PChar, kCure, tick))
        {
            return priceScroll(PChar, kCure, hereOnly);
        }
        if (const auto goal = goalCore(); goal.spell != 0)
        {
            return goal;
        }
        CoreScroll best{};
        for (const auto spellId : { kDia, kBanish })
        {
            auto pick = take(spellId);
            if (pick.spell == 0)
            {
                continue;
            }
            if (best.spell == 0 || pick.price < best.price)
            {
                best = pick;
            }
        }
        return best.spell != 0 ? best : unshelved;
    }
    if (job == xi::Job::BLM)
    {
        // Stone, Water, Aero, Fire, Blizzard, Thunder. The first one still missing.
        constexpr uint16 kStone = 159;
        constexpr uint16 kWater = 169;
        constexpr uint16 kAero  = 154;
        constexpr uint16 kFire  = 144;
        constexpr uint16 kBliz  = 149;
        constexpr uint16 kThun  = 164;
        if (const auto waiting = unreadCore(bot, PChar, { kStone, kWater, kAero, kFire, kBliz, kThun }, tick))
        {
            return heldUnread(waiting);
        }
        if (magicOffHolding(bot, PChar, { kStone, kWater, kAero, kFire, kBliz, kThun }, tick))
        {
            return {};
        }
        for (const auto spellId : { kStone, kWater, kAero, kFire, kBliz, kThun })
        {
            // After the first nuke, before the next one.
            if (spellId == kWater)
            {
                if (const auto sleep = sleepCore(); sleep.spell != 0)
                {
                    return sleep;
                }
            }
            if (!castReady(PChar, spellId) || scrollHeld(bot, PChar, spellId, tick))
            {
                continue;
            }
            return priceScroll(PChar, spellId, hereOnly);
        }
        return {};
    }
    if (job == xi::Job::RDM)
    {
        constexpr uint16 kCure = 1;
        constexpr uint16 kDia  = 23;
        if (const auto waiting = unreadCore(bot, PChar, { kCure, kDia }, tick))
        {
            return heldUnread(waiting);
        }
        if (magicOffHolding(bot, PChar, { kCure, kDia }, tick))
        {
            return {};
        }
        if (!castReady(PChar, kCure) || scrollHeld(bot, PChar, kCure, tick))
        {
            if (const auto goal = goalCore(); goal.spell != 0)
            {
                return goal;
            }
        }
        CoreScroll best{};
        for (const auto spellId : { kCure, kDia })
        {
            auto pick = take(spellId);
            if (pick.spell == 0)
            {
                continue;
            }
            if (best.spell == 0 || pick.price < best.price)
            {
                best = pick;
            }
        }
        if (best.spell == 0 && unshelved.spell == 0)
        {
            return sleepCore();
        }
        return best.spell != 0 ? best : unshelved;
    }

    const auto firstId = firstShopSpell(PChar);
    if (firstId == 0 || !castReady(PChar, firstId) || charutils::hasSpell(PChar, firstId) != 0)
    {
        return {};
    }
    if (charutils::getItemCount(PChar, static_cast<uint16>(firstId + kScrollBase)) > 0)
    {
        // In the bag. A temporary refusal still owes the read. A job that cannot cast it does not block a weapon or armour.
        if (coreReadOwed(bot, PChar, firstId, tick))
        {
            return heldUnread(firstId);
        }
        return {};
    }
    return priceScroll(PChar, firstId, hereOnly);
}

auto earlyScroll(Bot& bot, CCharEntity* PChar, const uint32 budget, const bool hereOnly, const timer::time_point tick) -> uint16
{
    if (PChar == nullptr || budget == 0)
    {
        return 0;
    }
    const auto pick = chooseCore(bot, PChar, hereOnly, tick);
    if (pick.unread)
    {
        // readScroll does nothing while natural magic is off, so the scroll in the bag is not a hold.
        if (!naturalMagicOn())
        {
            return 0;
        }
        return pick.item;
    }
    if (pick.item == 0 || pick.price == 0 || pick.price > budget)
    {
        return 0;
    }
    return pick.item;
}

auto coreSpellMissing(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    const auto job   = static_cast<uint8>(PChar->GetMJob());
    const auto level = PChar->GetMLevel();
    if (tick < bot.coreSpellUntil && bot.coreSpellJob == job && bot.coreSpellLevel == level)
    {
        return bot.coreSpellId != 0;
    }
    // An unshelved scroll keeps its spell id and a price of 0. It is not owed, so a gear hold is not blocked.
    // Unread in the bag still is. 0 in the cache is that "not owed" answer.
    const auto pick    = chooseCore(bot, PChar, false, tick);
    const bool owed    = pick.unread || (pick.price > 0 && pick.zone != 0);
    bot.coreSpellId    = owed ? pick.spell : 0;
    bot.coreSpellJob   = job;
    bot.coreSpellLevel = level;
    bot.coreSpellUntil = tick + std::chrono::minutes(1);
    return owed;
}

// WHM buys Cure, then Dia or Banish. BLM buys the six elementals in order. RDM buys Cure or Dia.
// Any other casting job buys only its first shop spell. A closed counter does not remove a spell from this list.
auto coreListSpell(const xi::Job job, const uint16 spellId) -> bool
{
    if (spellId == healergoal::kCureIi && healergoal::wants(healerSpellGoalsOn(), static_cast<uint8>(job)))
    {
        return true;
    }
    if (partySleepFixOn() && spellId == sleepfix::kSleep)
    {
        return job == xi::Job::BLM || job == xi::Job::RDM;
    }
    switch (job)
    {
        case xi::Job::WHM:
            return spellId == 1 || spellId == 23 || spellId == 28;
        case xi::Job::BLM:
            return spellId == 144 || spellId == 149 || spellId == 154 || spellId == 159 || spellId == 164 || spellId == 169;
        case xi::Job::RDM:
            return spellId == 1 || spellId == 23;
        default:
            return false;
    }
}

// This spell is still a purchase, not whichever scroll chooseCore would pick first. In the bag, known,
// or not one this job buys: it is not. A vendor that cannot be reached does not change the answer.
auto coreScrollWanted(Bot& bot, CCharEntity* PChar, const uint16 spellId, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || spellId == 0 || spellId >= MAX_SPELL_ID || !learnsScrolls(PChar->GetMJob()))
    {
        return false;
    }
    if (!castReady(PChar, spellId) || charutils::hasSpell(PChar, spellId) != 0)
    {
        return false;
    }
    const auto job  = PChar->GetMJob();
    const bool trio = job == xi::Job::WHM || job == xi::Job::BLM || job == xi::Job::RDM;
    // Same "already have it" test chooseCore uses. The three jobs count an EX starter (scrollHeld).
    // Any other job only looks at the shop scroll, so an EX Cure must not drop a PLD's earmark
    // while chooseCore is still going to buy the shop scroll.
    if (trio)
    {
        if (scrollInBag(bot, PChar, spellId, tick))
        {
            return false;
        }
        return coreListSpell(job, spellId);
    }
    if (charutils::getItemCount(PChar, static_cast<uint16>(spellId + kScrollBase)) > 0)
    {
        return false;
    }
    return spellId == firstShopSpell(PChar);
}

// Expiry, a job or level change, and a spell that is now known (dropStaleCoreFund). Also when that
// spell is no longer castable, or its scroll is no longer one this job would buy. A cheaper different
// pick from chooseCore, and a counter that cannot be reached, leave the gil where it is.
void clearStaleCoreFund(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    dropStaleCoreFund(bot, PChar);
    if (bot.coreFundItem == 0 || PChar == nullptr)
    {
        return;
    }
    if (bot.coreFundItem == kBronzeCap || bot.coreFundItem == kBronzeBody || bot.coreFundItem == kBronzeFeet)
    {
        // The bronze fund is not a scroll. Owning the piece ends it. Job, level, and the 30 minute cap
        // already ran in dropStaleCoreFund.
        if (charutils::getItemCount(PChar, bot.coreFundItem) > 0)
        {
            clearCoreFund(bot);
        }
        return;
    }
    if (bot.coreFundItem <= kScrollBase)
    {
        clearCoreFund(bot);
        return;
    }
    const auto spellId = static_cast<uint16>(bot.coreFundItem - kScrollBase);
    if (!coreScrollWanted(bot, PChar, spellId, tick))
    {
        clearCoreFund(bot);
    }
}

auto healerGoalOwed(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    healergoal::HoldFacts facts;
    facts.wants = PChar != nullptr && healergoal::wants(healerSpellGoalsOn(), static_cast<uint8>(PChar->GetMJob())) && naturalMagicOn() && smallPurseOn() &&
                  castReady(PChar, healergoal::kCureIi);
    if (!facts.wants)
    {
        return false;
    }
    facts.known = charutils::hasSpell(PChar, healergoal::kCureIi) != 0;
    if (facts.known)
    {
        return false;
    }
    // The same question goalCore asks: a counter with the scroll that this bot's road reaches. Nobody leaves a party for it.
    const bool inParty = PChar->PParty != nullptr;
    const auto zone    = static_cast<uint16>(PChar->getZone());
    if (tick >= bot.goalCounterUntil || bot.goalZone != zone || bot.goalParty != inParty)
    {
        const auto priced    = priceScroll(PChar, healergoal::kCureIi, inParty);
        bot.goalCounter      = priced.price != 0 && priced.zone != 0;
        bot.goalZone         = zone;
        bot.goalParty        = inParty;
        bot.goalCounterUntil = tick + std::chrono::minutes(1);
    }
    facts.inBag   = coreReadOwed(bot, PChar, healergoal::kCureIi, tick);
    facts.counter = bot.goalCounter;
    facts.resting = tick < bot.goalRestUntil;
    return healergoal::holds(facts);
}

auto coreFundHolds(const Bot& bot) -> bool
{
    return sleepfix::fundHolds(partySleepFixOn(), bot.coreFundItem);
}

auto scrollHoldsArmour(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!smallPurseOn() || PChar == nullptr)
    {
        return false;
    }
    const auto job   = static_cast<uint8>(PChar->GetMJob());
    const auto level = PChar->GetMLevel();
    if (tick < bot.scrollHoldUntil && bot.scrollHoldJob == job && bot.scrollHoldLevel == level)
    {
        return bot.scrollHold;
    }
    // A poor purse waits for a scroll at any price. At the old reserve or above, only one the share can pay.
    // Not a party: holdForWeapon already returned for one. hereOnly stays false.
    const bool poor   = gilOf(PChar) < kOldReserve;
    const auto budget = poor ? 0xFFFFFFFFu : earlySpend(PChar);
    const auto item   = budget != 0 ? earlyScroll(bot, PChar, budget, false, tick) : static_cast<uint16>(0);
    // PARTY_SLEEP_FIX: a scroll in the bag still holds (charutils count); a dear one holds only from half its price.
    const bool hold   = healerGoalOwed(bot, PChar, tick) || (item != 0 && (item != sleepfix::kSleepScroll || charutils::getItemCount(PChar, item) > 0 ||
                                    sleepfix::holdsGear(gilOf(PChar), sleepfix::sleepNeed(sleepfix::kSleepPrice))));
    bot.scrollHold      = hold;
    bot.scrollHoldJob   = job;
    bot.scrollHoldLevel = level;
    bot.scrollHoldUntil = tick + std::chrono::minutes(1);
    return hold;
}

// 0 when the bag holds no unlearned shop scroll and none of the three EX starters. Otherwise a mix of
// those item ids. chooseCore cannot report an unread core scroll without one, so an empty bag skips it.
// The mix changes when a scroll arrives or is learned, so the minute cache cannot outlive the bag.
auto unlearnedScrollStamp(CCharEntity* PChar) -> uint32
{
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return 0;
    }
    uint32 stamp = 0;
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (PItem == nullptr)
        {
            continue;
        }
        const auto id = PItem->getID();
        uint16     spellId = 0;
        if (id == 4608)
        {
            spellId = 1;
        }
        else if (id == 4606)
        {
            spellId = 23;
        }
        else if (id == 4607)
        {
            spellId = 159;
        }
        else if (id > kScrollBase)
        {
            const auto name = lowerCase(PItem->getName());
            if (name.rfind("scroll_", 0) != 0)
            {
                continue;
            }
            spellId = static_cast<uint16>(id - kScrollBase);
        }
        if (spellId != 0 && spellId < MAX_SPELL_ID && charutils::hasSpell(PChar, spellId) == 0)
        {
            stamp = (stamp ^ (0x9E3779B9u + id)) * 16777619u;
            if (stamp == 0)
            {
                stamp = id | 1u;
            }
        }
    }
    return stamp;
}

// A core scroll is in the bag and still owed, including one readScroll is skipping for a few minutes. Gear waits.
// Cached for a minute at this job, level, and bag. No unlearned scroll skips chooseCore.
auto coreReadWaiting(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!naturalMagicOn() || PChar == nullptr || bot.citizen)
    {
        return false;
    }
    const auto job   = static_cast<uint8>(PChar->GetMJob());
    const auto level = PChar->GetMLevel();
    const auto stamp = unlearnedScrollStamp(PChar);
    if (tick < bot.coreReadUntil && bot.coreReadJob == job && bot.coreReadLevel == level && bot.coreReadStamp == stamp)
    {
        return bot.coreReadWait;
    }
    const bool wait   = stamp != 0 && chooseCore(bot, PChar, false, tick).unread;
    bot.coreReadWait  = wait;
    bot.coreReadJob   = job;
    bot.coreReadLevel = level;
    bot.coreReadStamp = stamp;
    bot.coreReadUntil = tick + std::chrono::minutes(1);
    return wait;
}

auto bronzePiece(const uint16 item) -> bool
{
    return item == kBronzeCap || item == kBronzeBody || item == kBronzeFeet;
}

struct BronzeGap
{
    uint16 item{};
    uint32 price{};
};

// The cheapest empty-slot bronze cap, harness, or solea the purse cannot pay. 0 when the next
// piece is not one of those, or when the purse can already pay it.
auto unpaidBronze(CCharEntity* PChar, const bool hereOnly) -> BronzeGap
{
    BronzeGap best{};
    if (PChar == nullptr)
    {
        return best;
    }
    const auto cap  = spendCap(PChar);
    const auto pick = armourPick(PChar);
    for (std::size_t index = 0; index < kArmourSlots.size(); ++index)
    {
        if (PChar->getEquip(kArmourSlots[index]) != nullptr)
        {
            continue;
        }
        const auto item = pick.item[index];
        if (!bronzePiece(item))
        {
            continue;
        }
        // In the bag already, just not worn. clearStaleCoreFund drops the fund on the same count.
        // Buying again would be a second cap, harness, or solea.
        if (charutils::getItemCount(PChar, item) > 0)
        {
            continue;
        }
        const auto price = openPrice(PChar, item, hereOnly);
        if (price == 0 || price <= cap)
        {
            continue;
        }
        if (best.item == 0 || price < best.price)
        {
            best.item  = item;
            best.price = price;
        }
    }
    return best;
}

// One cheapest piece for an empty armour slot. The early buy stops after that piece.
auto oneArmour(CCharEntity* PChar, const bool hereOnly) -> uint16
{
    uint16 best  = 0;
    uint32 price = 0xFFFFFFFFu;
    for (const auto& want : shopCheapArmour(PChar))
    {
        const auto p = openPrice(PChar, want.item, hereOnly);
        if (p != 0 && p < price)
        {
            best  = want.item;
            price = p;
        }
    }
    return best;
}

auto inCity(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    return (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0 || PChar->inMogHouse();
}

auto sellableSlots(const Bot& bot, CCharEntity* PChar) -> int;

// The 20 minute cap was ending walks that leave the zone. A core scroll, or the sell that pays for it, gets 90 minutes.
// Same-zone counters stay on the short cap.
void stretchForeignTrip(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!bot.shop || PChar == nullptr)
    {
        return;
    }
    const auto& vendor = shops::kVendors[bot.shop->vendor];
    if (static_cast<uint16>(PChar->getZone()) == vendor.zone)
    {
        return;
    }
    bot.shop->until = tick + std::chrono::minutes(90);
}

// Gil an NPC would pay for everything this sell would give up. Base price is the vendor figure
// within a couple of percent (fame rank moves it by about 2.5).
auto surplusValue(const Bot& bot, CCharEntity* PChar) -> uint32
{
    if (PChar == nullptr)
    {
        return 0;
    }
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return 0;
    }
    uint64 sum = 0;
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (PItem == nullptr || keepItem(bot, PChar, PItem))
        {
            continue;
        }
        sum += static_cast<uint64>(PItem->getBasePrice()) * PItem->getQuantity();
        if (sum >= 0xFFFFFFFFu)
        {
            return 0xFFFFFFFFu;
        }
    }
    return static_cast<uint32>(sum);
}

// Sell loot and crystals until the purse can pay `need`, even when the bag is not full.
auto fundCoreSell(Bot& bot, CCharEntity* PChar, const uint32 need, const uint16 item, const bool here, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || need == 0)
    {
        return false;
    }
    // shopSmallPurse sells through here. A purchase does not. The hold blocks the sell only,
    // and the bag is not scanned while it runs.
    if (wageHoldBlocksSell(tick < bot.wageSellHoldUntil, false))
    {
        return false;
    }
    if (sellableSlots(bot, PChar) < 1)
    {
        return false;
    }
    int best  = -1;
    int score = 0;
    for (uint16 vendor = 0; vendor < std::size(shops::kVendors); ++vendor)
    {
        const auto& row = shops::kVendors[vendor];
        if (pastShop(row.zone) || vendorUnreached(PChar, row) || menuVendor(row) || row.guild != 0 || row.count == 0)
        {
            continue;
        }
        if (here && static_cast<uint16>(PChar->getZone()) != row.zone)
        {
            continue;
        }
        const auto sc = vendorScore(PChar, row);
        if (best < 0 || sc < score)
        {
            best  = static_cast<int>(vendor);
            score = sc;
        }
    }
    if (best < 0)
    {
        return false;
    }
    const bool cross = static_cast<uint16>(PChar->getZone()) != shops::kVendors[static_cast<uint16>(best)].zone;
    if (moveFreeOn() && tick < bot.shopCrossAfter && cross)
    {
        return false;
    }
    // Skipped when GIL_WAGE is off, so a fund sell of one stack is unchanged. The share is the gap still unpaid.
    if (gilWageOn() && !wageSaleCovers(surplusValue(bot, PChar), need, gilAboveFloor(PChar), cross))
    {
        return false;
    }
    beginTrip(bot, PChar, static_cast<uint16>(best), true, tick);
    if (!bot.shop)
    {
        return false;
    }
    bot.shop->fundGil   = need;
    bot.shop->fundItem  = item;
    bot.shop->fundJob   = static_cast<uint8>(PChar->GetMJob());
    bot.shop->fundLevel = PChar->GetMLevel();
    bot.shop->earlyBuy  = true;
    // The wage sells the surplus pile, not only enough for this one price.
    if (gilWageOn())
    {
        bot.shop->wage = true;
        gWageSellers.insert(bot.charId);
    }
    if (here && bot.shop->zone == PChar->getZone())
    {
        bot.shop->partyTown = true;
    }
    return true;
}

auto shopSmallPurse(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!smallPurseOn() || PChar == nullptr || bot.shop || bot.citizen)
    {
        return false;
    }
    if (PChar->isDead() || PChar->status != xi::Status::Normal || PChar->isInEvent())
    {
        return false;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        return false;
    }
    if (bot.fishing || bot.crafting || bot.gather || bot.bazaar || bot.auction || bot.mission || bot.hourglass || bot.order)
    {
        return false;
    }
    if (tick < bot.earlyBuyAt)
    {
        return false;
    }
    // A failed wage sell. fundCoreSell also refuses. Skipping the sell here, and not arming
    // earlyBuyAt for that skip, leaves a purchase free to start on this tick or the next.
    const bool sellHeld = wageHoldBlocksSell(tick < bot.wageSellHoldUntil, false);
    bool       skippedSell = false;
    clearStaleCoreFund(bot, PChar, tick);
    // A party stays in the town it is idle in. Walking it to another zone would leave the party.
    const bool here = PChar->PParty != nullptr;
    if (here && !inCity(PChar))
    {
        return false;
    }

    const auto budget = earlySpend(PChar);
    const bool focus  = soloFocusOn() && underSoloBand(static_cast<uint32>(PChar->GetMLevel()));
    // The core scroll comes before a weapon. An unaffordable weapon used to return here and the scroll never started.
    const auto core = chooseCore(bot, PChar, here, tick);
    // clearStaleCoreFund already dropped an earmark whose spell is known, uncastable, or no longer wanted.
    // A different cheaper pick does not. An unshelved scroll (price 0, zone 0) is not owed. A priced
    // counter, or an unread scroll in the bag, is. Natural magic off never reads, so that scroll is not.
    // PARTY_SLEEP_FIX: Sleep holds the gear only once the purse is half way to it.
    const bool sleepBuy = core.spell == sleepfix::kSleep && !core.unread;
    const bool oweCore  = (core.price > 0 && core.zone != 0 && (!sleepBuy || sleepfix::holdsGear(gilOf(PChar), sleepfix::sleepNeed(core.price)))) || (core.unread && naturalMagicOn());
    // Waiting for a turn: no earmark, and a weapon or armour may be bought below meanwhile.
    const bool goalBuy  = healergoal::isGoal(healerSpellGoalsOn(), core.item) && !core.unread;
    const bool queueing = sleepfix::queueing(sleepBuy, sleepfix::covers(gilOf(PChar), core.price),
                                             sleepfix::buyTurn(sleepBuys(true), core.zone, partyLocalMs(tick)), freeRoom(PChar)) ||
                          sleepfix::queueing(goalBuy, healergoal::canPay(gilAboveFloor(PChar), core.price),
                                             sleepfix::buyTurn(cureIiBuys(), core.zone, partyLocalMs(tick)), freeRoom(PChar));
    if (queueing && bot.coreFundItem == core.item)
    {
        clearCoreFund(bot);
    }
    if (core.unread)
    {
        // In the bag, not learned. Read it before a weapon, armour, or the next scroll.
        // With natural magic off the read never runs, so the scroll is not owed and a weapon or armour may be bought.
        if (naturalMagicOn())
        {
            waitEarly(bot, tick, std::chrono::minutes(1));
            return false;
        }
    }
    else if (core.spell != 0 && !queueing)
    {
        auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(core.spell));
        // Under 1000 gil the share does not apply: spend gil above the floor.
        // A fund sell stops on that same figure, so the buy after it may too. At or above 1000, a direct buy keeps the share.
        const bool poorPurse = gilOf(PChar) < kOldReserve;
        bool       fundBuy   = bot.coreFundItem == core.item && bot.coreFund != 0 && core.price > 0 && core.price <= bot.coreFund;
        auto       cap       = (poorPurse || fundBuy) ? gilAboveFloor(PChar) : earlySpend(PChar);
        // Nothing left to sell, and gil above the floor covers the scroll the share will not. Buy it as if the fund sell had run.
        if ((cap == 0 || core.price > cap) && core.price > 0 &&
            (sleepBuy ? sleepfix::covers(gilOf(PChar), core.price)
                      : (healergoal::isGoal(healerSpellGoalsOn(), core.item) || sellableSlots(bot, PChar) < 1) && gilAboveFloor(PChar) >= core.price))
        {
            noteCoreFund(bot, PChar, core.item, core.price, true);
            cap = gilAboveFloor(PChar);
        }
        const bool canPay = cap > 0 && core.price > 0 && core.price <= cap && (!sleepBuy || sleepfix::covers(gilOf(PChar), core.price));
        if (canPay)
        {
            const std::vector<ShopBuy> wants{ ShopBuy{ core.item, 1 } };
            uint16                     unsold = 0;
            if (!shopForSupplies(bot, PChar, wants, unsold, true, false, here, true, core.price) || !bot.shop)
            {
                if (sleepBuy || goalBuy)
                {
                    clearCoreFund(bot); // no walk started, so nothing is set aside
                }
                waitEarly(bot, tick, std::chrono::minutes(1));
                return false;
            }
            stretchForeignTrip(bot, PChar, tick);
            if (here && bot.shop->zone == PChar->getZone())
            {
                bot.shop->partyTown = true;
            }
            else if (here)
            {
                // The trip did not stay, and it bought nothing. A fund waiting on this scroll is cleared with it.
                releaseShop(bot);
                return false;
            }
            // The trip is walking. "wants scroll" is that plan, not a line with nowhere to go.
            if (PSpell != nullptr)
            {
                noteScroll(bot, PSpell, core.zone, tick);
            }
            return true;
        }
        // Gil from a crystal or a drop, then the buy. One stack is enough to start when GIL_WAGE is off.
        // On, the pile has to be a share of the price before the walk. The trip stops once it covers the scroll.
        // sellHeld: do not start that sell, and do not treat the skip as a failed buy.
        if (core.price > 0 && sellHeld)
        {
            skippedSell = true;
        }
        else if (core.price > 0 && fundCoreSell(bot, PChar, sleepBuy ? sleepfix::sleepNeed(core.price) : core.price, core.item, here, tick))
        {
            if (PSpell != nullptr)
            {
                noteScroll(bot, PSpell, core.zone, tick);
            }
            stretchForeignTrip(bot, PChar, tick);
            return true;
        }
        if (budget == 0 && gilOf(PChar) == 0)
        {
            noteNoGil(bot);
        }
        if (core.price > 0)
        {
            noteBroke(bot);
        }
        // Nothing to sell and the purse does not cover the counter. Keep fighting. Say so once an hour.
        if (PSpell != nullptr && core.price > 0 && throttle(bot, 0xB2000u, static_cast<uint32>(core.spell), std::chrono::hours(1), tick))
        {
            ShowInfoFmt("bots: {} can't afford scroll {} yet ({} gil, price {})", bot.name, prettyName(PSpell->getName()), gilOf(PChar), core.price);
        }
        // Can't pay for the scroll and nothing in the bag funds it. Only an empty main hand continues, and not into armour.
    }
    else if (budget == 0)
    {
        if (gilOf(PChar) == 0)
        {
            noteNoGil(bot);
        }
        waitEarly(bot, tick, std::chrono::minutes(1));
        return false;
    }

    // Gil earmarked for one scroll is not spent on a weapon or armour, and that trip would drop the earmark.
    // A bronze fund is the armour buy: spend it on that cap, harness, or solea.
    if (gilWageOn() && bronzePiece(bot.coreFundItem) && bot.coreFund != 0 && gilAboveFloor(PChar) >= bot.coreFund)
    {
        const std::vector<ShopBuy> wants{ ShopBuy{ bot.coreFundItem, 1 } };
        uint16                     unsold = 0;
        if (!shopForSupplies(bot, PChar, wants, unsold, true, false, here, true, bot.coreFund) || !bot.shop)
        {
            waitEarly(bot, tick, std::chrono::minutes(1));
            return false;
        }
        stretchForeignTrip(bot, PChar, tick);
        if (here && bot.shop->zone == PChar->getZone())
        {
            bot.shop->partyTown = true;
        }
        else if (here)
        {
            releaseShop(bot);
            return false;
        }
        bot.shop->wage = true;
        gWageSellers.insert(bot.charId);
        return true;
    }
    if (coreFundHolds(bot))
    {
        if (!skippedSell)
        {
            waitEarly(bot, tick, std::chrono::minutes(1));
        }
        return false;
    }

    // The scroll is still owed. Armour would spend the gil the fund sell is waiting on.
    // HEALER_SPELL_GOALS: also while no counter in this town sells Cure II.
    if ((oweCore || healerGoalOwed(bot, PChar, tick)) && holdsMainWeapon(PChar))
    {
        if (!skippedSell)
        {
            waitEarly(bot, tick, std::chrono::minutes(1));
        }
        return false;
    }

    const bool poor = gilOf(PChar) < kOldReserve;
    uint16     item = 0;
    if (!holdsMainWeapon(PChar))
    {
        // No core spell left. A purse at or above the old reserve, with PLAYER_ITEMS on, spends its own gil on the weapon.
        if (!poor && playerItemsOn())
        {
            return false;
        }
        // In a party, only a weapon sold in this town. The best piece in another nation must not hide one here.
        const auto offer = smallPurseWeapon(PChar, budget, here);
        const auto price = offer != 0 ? openPrice(PChar, offer, here) : 0u;
        if (price != 0 && price <= budget)
        {
            item = offer;
        }
        else if (smallPurseWeaponAny(PChar, here))
        {
            // A weapon exists, and this purse cannot pay yet. Armour would spend that gil.
            waitEarly(bot, tick, std::chrono::minutes(1));
            return false;
        }
    }
    // Under the focus, armour stays blocked. So does a purse that still owes a core scroll.
    if (item == 0 && poor && !focus && !oweCore)
    {
        item = oneArmour(PChar, here);
        // GIL_WAGE only. Off, an unworn bronze piece in the bag is still the armour buy.
        // On, that piece is not an empty slot. unpaidBronze below looks for the next one.
        if (gilWageOn() && bronzePiece(item) && charutils::getItemCount(PChar, item) > 0)
        {
            item = 0;
        }
    }
    if (item == 0 && gilWageOn() && poor && !focus && !oweCore)
    {
        const auto gap = unpaidBronze(PChar, here);
        if (gap.item != 0 && sellHeld)
        {
            skippedSell = true;
        }
        else if (gap.item != 0 && fundCoreSell(bot, PChar, gap.price, gap.item, here, tick))
        {
            stretchForeignTrip(bot, PChar, tick);
            return true;
        }
    }
    if (item == 0)
    {
        if (!skippedSell)
        {
            waitEarly(bot, tick, std::chrono::minutes(1));
        }
        return false;
    }

    const std::vector<ShopBuy> wants{ ShopBuy{ item, 1 } };
    uint16                     unsold = 0;
    if (!shopForSupplies(bot, PChar, wants, unsold, true, false, here, true) || !bot.shop)
    {
        waitEarly(bot, tick, std::chrono::minutes(1));
        return false;
    }
    if (here && bot.shop->zone == PChar->getZone())
    {
        bot.shop->partyTown = true;
    }
    else if (here)
    {
        releaseShop(bot);
        return false;
    }
    return true;
}

auto playerHelpRole(const Bot& bot) -> bool
{
    if (sageBot(bot) || isSageChar(bot.charId) || crafterBot(bot) || fillerBot(bot) || subhelpBot(bot) || huntHelpActive(bot.charId) || bot.helpMob != 0)
    {
        return true;
    }
    if (haremOn() && bot.haremBot)
    {
        return true;
    }
    return bot.order.has_value() || bot.mission.has_value();
}

auto coreScrollItem(const uint16 item) -> bool
{
    switch (item)
    {
        case 4609: // Cure
        case 4631: // Dia
        case 4636: // Banish
        case 4767: // Stone
        case 4777: // Water
        case 4762: // Aero
        case 4752: // Fire
        case 4757: // Blizzard
        case 4772: // Thunder
            return true;
        default:
            return false;
    }
}

// The one scroll a party errand may leave for: the job's first spell. WHM Cure, BLM Stone, RDM Cure or
// Dia (whichever is bought first), every other job the spell firstShopSpell picks. Dia after Cure,
// Banish, and the later elementals are not this.
auto partyErrandScroll(CCharEntity* PChar, const uint16 item) -> bool
{
    if (PChar == nullptr || item <= kScrollBase)
    {
        return false;
    }
    const auto spellId = static_cast<uint16>(item - kScrollBase);
    switch (PChar->GetMJob())
    {
        case xi::Job::WHM:
            return spellId == 1;
        case xi::Job::BLM:
            return spellId == 159;
        case xi::Job::RDM:
            return spellId == 1 || spellId == 23;
        default:
            break;
    }
    const auto first = firstShopSpell(PChar);
    return first != 0 && spellId == first;
}

auto coreShopTrip(const Bot& bot) -> bool
{
    if (!bot.shop)
    {
        return false;
    }
    auto* PChar = bot.entity();
    // Leaving a real player's party is only for a mage that can cast nothing, and only that first
    // scroll. A later one is bought while the party is idle in town (partyTown).
    if (!knowsNoSpells(PChar))
    {
        return false;
    }
    if (bot.shop->fundGil != 0 && partyErrandScroll(PChar, bot.shop->fundItem))
    {
        return true;
    }
    for (uint8 i = 0; i < bot.shop->count; ++i)
    {
        if (partyErrandScroll(PChar, bot.shop->line[i].item))
        {
            return true;
        }
    }
    return false;
}

auto startCorePartyTrip(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!smallPurseOn() || PChar == nullptr || bot.shop || bot.citizen || playerHelpRole(bot))
    {
        return false;
    }
    if (PChar->isDead() || PChar->status != xi::Status::Normal || PChar->isInEvent() || tick < bot.earlyBuyAt)
    {
        return false;
    }
    // Expiry, job, level, and a learned spell. The heavier "still wanted" check waits for the shelf clock.
    dropStaleCoreFund(bot, PChar);
    if (tick < bot.coreShelfUntil)
    {
        return false;
    }
    clearStaleCoreFund(bot, PChar, tick);
    // A job that never learns scrolls, or a mage who owes nothing, must not push earlyBuyAt. Every party
    // bot used to wait a minute here, including the ones with no scroll to buy.
    if (!learnsScrolls(PChar->GetMJob()))
    {
        if (bot.coreFundItem != 0)
        {
            clearCoreFund(bot);
        }
        return false;
    }
    // A mage that already has a spell does not walk off. Dia, Banish, and the later elementals are
    // bought the same way a weapon is: while the party is idle in this town (partyTown).
    if (!knowsNoSpells(PChar))
    {
        bot.coreShelfUntil = tick + std::chrono::minutes(1);
        return false;
    }
    const auto core = chooseCore(bot, PChar, false, tick);
    if (core.spell == 0)
    {
        // Nothing this call would buy. The earmark stays when that spell is still wanted
        // (clearStaleCoreFund). Remember the miss here, not on earlyBuyAt, so the vendor walk
        // is not every tick and an in-town weapon buy is not held up by the clock.
        bot.coreShelfUntil = tick + std::chrono::minutes(1);
        return false;
    }
    if (core.unread)
    {
        waitEarly(bot, tick, std::chrono::minutes(1));
        return false;
    }
    if (core.price == 0 || core.zone == 0)
    {
        // Owed, and no open counter. The earmark stays. earlyBuyAt would block a weapon in this town.
        bot.coreShelfUntil = tick + std::chrono::minutes(1);
        return false;
    }
    auto*      PSpell    = spell::GetSpell(static_cast<xi::Spell>(core.spell));
    const bool poorPurse = gilOf(PChar) < kOldReserve;
    // Same rule as shopSmallPurse: only a fund raised for this scroll lifts the share.
    const bool fundBuy   = bot.coreFundItem == core.item && bot.coreFund != 0 && core.price <= bot.coreFund;
    const auto cap       = (poorPurse || fundBuy) ? gilAboveFloor(PChar) : earlySpend(PChar);
    const bool canPay    = cap > 0 && core.price <= cap;
    // S415 R33 (6): a leading mage's first scroll is not refused by leadHoldsShop (beginTrip reads this while it is set).
    struct ErrandBegin
    {
        ErrandBegin() { coreErrandBegin = true; }
        ~ErrandBegin() { coreErrandBegin = false; }
        ErrandBegin(const ErrandBegin&)            = delete;
        ErrandBegin& operator=(const ErrandBegin&) = delete;
    } errandBegin;
    if (canPay)
    {
        const std::vector<ShopBuy> wants{ ShopBuy{ core.item, 1 } };
        uint16                     unsold = 0;
        if (!shopForSupplies(bot, PChar, wants, unsold, true, false, false, true, core.price) || !bot.shop)
        {
            waitEarly(bot, tick, std::chrono::minutes(1));
            return false;
        }
    }
    else if (wageHoldBlocksSell(tick < bot.wageSellHoldUntil, false))
    {
        // The sell waits. Do not arm earlyBuyAt, or the scroll buy waits with it.
        return false;
    }
    else if (!fundCoreSell(bot, PChar, core.price, core.item, false, tick))
    {
        waitEarly(bot, tick, std::chrono::minutes(1));
        return false;
    }
    if (!bot.shop)
    {
        return false;
    }
    bot.shop->partyErrand = true;
    stretchForeignTrip(bot, PChar, tick);
    if (PSpell != nullptr)
    {
        noteScroll(bot, PSpell, core.zone, tick);
    }
    return true;
}

void sayCorePartyErrand(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!bot.shop || !bot.shop->partyErrand || PChar == nullptr || PChar->PParty == nullptr)
    {
        return;
    }
    if (!throttle(bot, 0xB2100u, static_cast<uint32>(bot.shop->zone), std::chrono::minutes(30), tick))
    {
        return;
    }
    const auto  town    = zoneLabel(bot.shop->zone);
    std::string spell   = "a spell";
    uint16      spellId = 0;
    for (uint8 i = 0; i < bot.shop->count; ++i)
    {
        if (coreScrollItem(bot.shop->line[i].item))
        {
            spellId = static_cast<uint16>(bot.shop->line[i].item - kScrollBase);
            break;
        }
    }
    if (spellId == 0)
    {
        spellId = chooseCore(bot, PChar, false, tick).spell;
    }
    if (spellId != 0)
    {
        if (auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(spellId)); PSpell != nullptr)
        {
            spell = prettyName(PSpell->getName());
        }
    }
    partySay(bot, fmt::format("No {} yet, running to {} to buy it, back soon", spell, town));
}

// A vendor who is open and will sell this item to this bot.
auto rodVendorOk(CCharEntity* PChar, const uint16 item) -> bool
{
    const auto found = gByItem.find(item);
    if (PChar == nullptr || found == gByItem.end())
    {
        return false;
    }
    for (const auto& shelf : found->second)
    {
        const auto& vendor = shops::kVendors[shelf.vendor];
        const auto& offer  = shops::kOffers[shelf.offer];
        if (openNow(vendor) && rankOk(PChar, offer) && !vendorUnreached(PChar, vendor))
        {
            return true;
        }
    }
    return false;
}

// The rod that broke, when a vendor still sells it and the level can use it.
// Otherwise the cheapest rod this level can use that the purse can cover.
// Most rods share a level, so ordering by req level was gByItem key order.
auto replacementRod(CCharEntity* PChar, const uint16 broken) -> uint16
{
    if (PChar == nullptr)
    {
        return 0;
    }
    const auto level = PChar->GetMLevel();
    // The same cap shopForFishing will spend: the share, or the small-purse floor when that is higher.
    auto purse = budgetOf(PChar);
    if (smallPurseOn() && gilOf(PChar) < kOldReserve)
    {
        const auto floor = shopGilFloor();
        if (purse < floor)
        {
            purse = std::min(gilOf(PChar), floor);
        }
    }
    if (broken != 0 && fishingPiece(broken, level, true) && rodVendorOk(PChar, broken))
    {
        uint32 price = 0xFFFFFFFFu;
        if (const auto found = gByItem.find(broken); found != gByItem.end())
        {
            for (const auto& shelf : found->second)
            {
                const auto& vendor = shops::kVendors[shelf.vendor];
                const auto& offer  = shops::kOffers[shelf.offer];
                const auto pay = nationBuyPrice(PChar, vendor, offer.price);
                if (openNow(vendor) && rankOk(PChar, offer) && !vendorUnreached(PChar, vendor) && pay != 0 && pay < price)
                {
                    price = pay;
                }
            }
        }
        if (price <= purse)
        {
            return broken;
        }
    }
    uint16     bestId    = 0;
    uint32     bestPrice = 0xFFFFFFFFu;
    for (const auto& [item, list] : gByItem)
    {
        if (!fishingPiece(item, level, true))
        {
            continue;
        }
        for (const auto& shelf : list)
        {
            const auto& vendor = shops::kVendors[shelf.vendor];
            const auto& offer  = shops::kOffers[shelf.offer];
            const auto pay = nationBuyPrice(PChar, vendor, offer.price);
            if (!openNow(vendor) || !rankOk(PChar, offer) || vendorUnreached(PChar, vendor) || pay == 0 || pay > purse || pay >= bestPrice)
            {
                continue;
            }
            bestId    = item;
            bestPrice = pay;
        }
    }
    return bestId;
}

// S415 R51: why shopForFishing bought nothing, once per bot per reason per 30 minutes. 240 "has no usable rod or
// bait" lines in 16 h could not be told apart.
static void noteFishShop(Bot& bot, const uint32 reason, const std::string_view why, const uint32 price = 0)
{
    if (!throttle(bot, 0xB2200u, reason, std::chrono::minutes(30), timer::now()))
    {
        return;
    }
    if (auto* PChar = bot.entity(); price != 0 && PChar != nullptr)
    {
        ShowInfoFmt("bots: {} skips the fishing shop: {} (price {}, gil {})", bot.name, why, price, gilOf(PChar));
        return;
    }
    ShowInfoFmt("bots: {} skips the fishing shop: {}", bot.name, why);
}

auto shopForFishing(Bot& bot, CCharEntity* PChar, const uint16 preferRod, const uint16 preferBait) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (shutOut(bot))
    {
        noteFishShop(bot, 1, "shut out");
        return false;
    }
    if (!shoppingOn())
    {
        noteFishShop(bot, 2, "SHOPPING off");
        return false;
    }
    if (bot.shop)
    {
        noteFishShop(bot, 3, "already on a shop trip");
        return false;
    }
    const auto level = PChar->GetMLevel();
    // A stack already in the ammo slot is not in the bag. One worm used to count as stocked.
    auto qtyOf = [&](const uint16 id) -> uint32
    {
        if (id == 0)
        {
            return 0;
        }
        uint32 count = 0;
        if (auto* PBag = PChar->getStorage(xi::Container::Inventory))
        {
            for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
            {
                const auto* PItem = PBag->GetItem(slot);
                if (PItem != nullptr && PItem->getID() == id)
                {
                    count += PItem->getQuantity();
                }
            }
        }
        if (const auto* PRod = PChar->getEquip(SLOT_RANGED); PRod != nullptr && PRod->getID() == id)
        {
            count += PRod->getQuantity();
        }
        if (const auto* PBait = PChar->getEquip(SLOT_AMMO); PBait != nullptr && PBait->getID() == id)
        {
            count += PBait->getQuantity();
        }
        return count;
    };
    auto baitOnHand = [&]() -> uint32
    {
        uint32 count = 0;
        if (auto* PBag = PChar->getStorage(xi::Container::Inventory))
        {
            for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
            {
                const auto* PItem = PBag->GetItem(slot);
                if (PItem != nullptr && fishingPiece(PItem->getID(), level, false))
                {
                    count += PItem->getQuantity();
                }
            }
        }
        if (const auto* PBait = PChar->getEquip(SLOT_AMMO); PBait != nullptr && fishingPiece(PBait->getID(), level, false))
        {
            count += PBait->getQuantity();
        }
        return count;
    };
    constexpr uint32 kStack = 12;

    std::vector<ShopBuy> wants;
    // A spare usable rod is enough. The broken id is gone, and that used to buy another anyway.
    const bool holdsRod = holdingFishing(PChar, true);
    uint16     rod      = 0;
    if (!holdsRod)
    {
        if (preferRod != 0)
        {
            // Same rod when a vendor sells it. Otherwise the cheapest this purse can cover.
            rod = replacementRod(PChar, preferRod);
        }
        // S415 R51: replacementRod is capped by the 30% share. A purse the share cannot cover still tries the
        // cheapest rod; the gil above the floor decides below.
        if (rod == 0)
        {
            rod = cheapestFishing(PChar, true);
            if (rod == 0 && fishingPiece(kWillowRod, level, true))
            {
                rod = kWillowRod;
            }
        }
        if (rod != 0)
        {
            wants.push_back(ShopBuy{ rod, 1 });
        }
    }
    // A preferred bait the level cannot use falls through to the cheapest, as it did when none was preferred.
    const bool preferOk = preferBait != 0 && fishingPiece(preferBait, level, false);
    if (preferOk && qtyOf(preferBait) < kStack)
    {
        const auto have = qtyOf(preferBait);
        const auto qty  = have == 0 ? xirand::GetRandomNumber<uint16>(12, 25) : static_cast<uint16>(kStack - have);
        wants.push_back(ShopBuy{ preferBait, qty });
    }
    else if (!preferOk && baitOnHand() < kStack)
    {
        auto bait = cheapestFishing(PChar, false);
        if (bait == 0 && fishingPiece(kLugworm, level, false))
        {
            bait = kLugworm;
        }
        if (bait != 0)
        {
            const auto have = qtyOf(bait);
            const auto qty  = have == 0 ? xirand::GetRandomNumber<uint16>(12, 25) : static_cast<uint16>(kStack - have);
            wants.push_back(ShopBuy{ bait, qty });
        }
    }
    // S415 R51c: ahead of the stocked check. A rodless bot with a stack of bait and no rod for its level had an
    // empty list and logged "rod and bait stocked".
    if (!holdsRod && rod == 0)
    {
        noteFishShop(bot, 5, "no rod for this level in reach");
        return false;
    }
    if (wants.empty())
    {
        noteFishShop(bot, 4, "rod and bait stocked");
        return false;
    }
    // The share of the gil left after the early buy can be less than one lugworm. This trip may spend the floor.
    uint32 atLeast = 0;
    if (smallPurseOn() && gilOf(PChar) < kOldReserve)
    {
        const auto floor = shopGilFloor();
        if (budgetOf(PChar) < floor)
        {
            atLeast = floor;
        }
    }
    // S415 R51: a bot with no rod bought bait alone when the share could not cover the rod (Willow 71-360 gil
    // needs 240+ gil at 30%), and still had no rod. The rod must fit the gil above SHOP_GIL_FLOOR; then the
    // trip may spend the rod plus the bait, up to that gil. It does not fit: nothing is bought.
    if (!holdsRod)
    {
        uint32 rodPrice = 0;
        uint16 rodZone  = 0;
        if (!supplyShelf(PChar, rod, rodPrice, rodZone))
        {
            noteFishShop(bot, 6, "no open rod vendor in reach");
            return false;
        }
        uint32 baitCost = 0;
        for (const auto& want : wants)
        {
            uint32 price = 0;
            uint16 zone  = 0;
            if (want.item != rod && supplyShelf(PChar, want.item, price, zone))
            {
                baitCost += price * want.qty;
            }
        }
        const auto gil   = gilOf(PChar);
        const auto floor = shopGilFloor();
        const auto spend = triptime::firstRodSpend(false, rodPrice, baitCost, gil > floor ? gil - floor : 0, atLeast);
        if (!spend.fits)
        {
            noteFishShop(bot, 7, "rod too dear", rodPrice);
            return false;
        }
        atLeast = spend.atLeast;
    }
    uint16 unsold = 0;
    if (!shopForSupplies(bot, PChar, wants, unsold, false, false, false, false, atLeast))
    {
        noteFishShop(bot, 8, "vendor trip refused (see 'skips shopping')");
        return false;
    }
    return true;
}

// S415 R51d (D, UNBLOCK_GRANTS, owner rule Dec 8): 61 "has no usable rod or bait" lines on 41.5.33, 59 of them "rod too
// dear" (rods 73-1287 gil, bot gil median 122), 0 fish. A bot that holds no usable rod in the bag or the ranged slot,
// or no bait, and could not buy them, gets a rod (the guide's, else the cheapest sold, else Willow) and/or one stack of
// bait (the guide's, else the cheapest sold, else Lugworm), at most once per 6 h per charId. True when it landed.
auto grantFishingKit(Bot& bot, CCharEntity* PChar, const uint16 preferRod, const uint16 preferBait, const char* why) -> bool
{
    static unblock::GrantLedger<timer::time_point> grants;
    const auto                                     now = timer::now();
    if (!unblockGrantsOn() || PChar == nullptr || PChar->loc.zone == nullptr || !grants.due(PChar->id, unblock::GrantKind::FishingKit, now))
    {
        return false;
    }
    const auto level = PChar->GetMLevel();
    // S415 R51e: a named bait (the guide passes it only when the bot holds none of it) is the bait need, whatever other
    // bait the bot holds, and only that bait is granted (unblock::kitBait).
    const auto need  = unblock::fishingKitNeed(holdingFishing(PChar, true), preferBait != 0 || !holdingFishing(PChar, false) ? 0u : 1u);
    uint16     rod   = 0;
    uint16     bait  = 0;
    if (need.rod)
    {
        rod = fishingPiece(preferRod, level, true) ? preferRod : cheapestFishing(PChar, true);
        rod = rod != 0 ? rod : (fishingPiece(kWillowRod, level, true) ? kWillowRod : 0);
    }
    if (need.bait)
    {
        uint16 fallback = 0;
        if (preferBait == 0)
        {
            fallback = cheapestFishing(PChar, false);
            fallback = fallback != 0 ? fallback : (fishingPiece(kLugworm, level, false) ? kLugworm : 0);
        }
        bait = unblock::kitBait(preferBait, fishingPiece(preferBait, level, false), fallback);
    }
    if ((need.rod && rod == 0) || (need.bait && bait == 0) || (rod == 0 && bait == 0))
    {
        return false;
    }
    auto* PInv = PChar->getStorage(xi::Container::Inventory);
    if (PInv == nullptr || PInv->GetFreeSlotsCount() < (rod != 0 ? 1u : 0u) + (bait != 0 ? 1u : 0u))
    {
        return false;
    }
    // A rod the evidence counted in another container (35 of 51 bots): the check reads the bag and the ranged slot only.
    const bool elsewhere = rod != 0 && charutils::getItemCount(PChar, rod) > 0;
    // S415 R51e: one stack of it (a lure: 1).
    const auto* PBaitRow = bait != 0 ? xi::items::lookup(bait) : nullptr;
    const auto  baitQty  = unblock::kitBaitQty(PBaitRow != nullptr ? PBaitRow->getStackSize() : 1u);
    auto       claim     = ItemClaimTransaction::start(PChar);
    bool       ok        = claim != nullptr;
    ok = ok && (rod == 0 || claim->give(xi::Container::Inventory, rod, 1, Silence::Yes).has_value());
    ok = ok && (bait == 0 || claim->give(xi::Container::Inventory, bait, baitQty, Silence::Yes).has_value());
    if (!ok || !claim->commit())
    {
        return false;
    }
    grants.stamp(PChar->id, unblock::GrantKind::FishingKit, now);
    std::string what;
    if (rod != 0)
    {
        what = itemLabel(rod);
    }
    if (bait != 0)
    {
        what += fmt::format("{}{} x{}", what.empty() ? "" : " and ", itemLabel(bait), baitQty);
    }
    ShowInfoFmt("bots: {} granted {} (unblock: {}{}, gil {})", bot.name, what, why != nullptr ? why : "no rod or bait",
                elsewhere ? "; holds that rod outside the bag" : "", gilOf(PChar));
    return true;
}

// UNBLOCK_GRANTS only. A party bot with no table food and no share that buys one, for 2 hours, once per 6 hours.
void considerFoodGrant(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!foodOn() || !unblockGrantsOn() || PChar == nullptr || PChar->PAI == nullptr)
    {
        return;
    }

    static std::unordered_map<uint32, timer::time_point>                        nextLook;
    static std::unordered_map<uint32, std::pair<uint32, timer::time_point>>     dry;
    static food::GrantLedger<timer::time_point>                                 ledger;

    auto& next = nextLook[bot.charId];
    if (next != timer::time_point{} && tick < next)
    {
        return;
    }
    next = tick + std::chrono::seconds(10);

    const auto inParty = PChar->PParty != nullptr;
    const auto hasFood = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Food);
    if (!inParty || hasFood || PChar->isDead() || holdsTableFood(PChar))
    {
        dry.erase(bot.charId);
        return;
    }
    if (charZoning(PChar) || PChar->isInEvent())
    {
        return;
    }

    const auto partyId = static_cast<uint32>(PChar->PParty->GetPartyID());
    const auto role    = food::roleOf(static_cast<uint8>(PChar->GetMJob()));
    const auto level   = static_cast<uint8>(PChar->GetMLevel());
    std::array<food::Food, 8> sold{};
    std::size_t               n = 0;
    for (const auto& item : food::foodsFor(role))
    {
        if (!shopSells(item.id) || n >= sold.size())
        {
            continue;
        }
        sold[n] = item;
        ++n;
    }
    if (n == 0)
    {
        dry.erase(bot.charId);
        return;
    }
    const auto rows   = std::span<const food::Food>(sold.data(), n);
    const auto afford = food::pickBuy(rows, level, budgetOf(PChar));
    // The two hours are time they could not pay, not time they merely held no food.
    if (afford.id != 0)
    {
        dry.erase(bot.charId);
        return;
    }
    auto& row = dry[bot.charId];
    if (row.second == timer::time_point{} || row.first != partyId)
    {
        row.first  = partyId;
        row.second = tick;
        return;
    }
    const auto secs = std::chrono::duration_cast<std::chrono::seconds>(tick - row.second).count();
    food::GrantFacts facts;
    facts.grantsOn        = unblockGrantsOn();
    facts.inParty         = true;
    facts.hasFood         = false;
    facts.holdsFood       = false;
    facts.canAfford       = false;
    facts.drySeconds      = secs;
    facts.grantedRecently = !ledger.due(bot.charId, tick);
    if (!food::shouldGrant(facts))
    {
        return;
    }
    const auto give = food::grantOf(rows, level);
    if (give.id == 0 || give.qty == 0)
    {
        return;
    }
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr || bag->GetFreeSlotsCount() == 0)
    {
        return;
    }
    auto claim = ItemClaimTransaction::start(PChar);
    if (claim == nullptr)
    {
        return;
    }
    if (!claim->give(xi::Container::Inventory, give.id, give.qty, Silence::Yes).has_value())
    {
        return;
    }
    if (!claim->commit())
    {
        return;
    }
    ledger.stamp(bot.charId, tick);
    dry.erase(bot.charId);
    noteFoodGrant();
    ShowInfoFmt("bots: {} granted {} x{} (unblock: food)", bot.name, itemLabel(give.id), give.qty);
}

// Inside the mart. kShopNear (5.5) is still at the doorway: the door is about 8 yalms from her counter.
// The walk aims closer than the talk check. walkTo already inside its radius only clears the path,
// so a stop a fraction past the old 4.0 check (the radius it was given) used to walk again forever.
constexpr float kRegineNear = 4.5f;
constexpr float kRegineWalk = 3.0f;

void noteRegine(Bot& bot, const uint8 code, const char* step, const int eventId, const int option, const uint32 npcId, const float dist)
{
    if (!soloLogOn() || step == nullptr)
    {
        return;
    }
    if (bot.shop && bot.shop->regineLog == code)
    {
        return;
    }
    if (bot.shop)
    {
        bot.shop->regineLog = code;
    }
    ShowInfoFmt("bots: {} regine {} event {} option {} npc {} dist {:.1f}", bot.name, step, eventId, option, npcId, dist);
}

// The named NPC, spawned, and not the door that shares the room. The door's script name is _6g5.
auto regineLive(CCharEntity* PChar) -> CNpcEntity*
{
    if (PChar == nullptr)
    {
        return nullptr;
    }
    auto* npc = findNpc(PChar, "Regine");
    if (npc == nullptr || npc->PAI == nullptr || !npc->PAI->IsSpawned() || npc->status != xi::Status::Normal)
    {
        return nullptr;
    }
    if (npc->look.size == static_cast<uint16>(MODEL_DOOR) || npc->packetName.rfind("Door", 0) == 0 || npc->getName() != "Regine")
    {
        return nullptr;
    }
    return npc;
}

auto savingGoals() -> healergoal::Goals
{
    return { partySleepFixOn(), healerSpellGoalsOn() };
}

// This trip buys, or sells to pay for, a scroll its mage saves for.
auto savingTrip(const ShopTrip& trip) -> bool
{
    return healergoal::savingGoal(savingGoals(), trip.fundItem) ||
           std::any_of(trip.line, trip.line + trip.count, [](const ShopBuy& want) { return healergoal::savingGoal(savingGoals(), want.item); });
}

auto onShopTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!bot.shop)
    {
        return false;
    }
    dropStaleCoreFund(bot, PChar);
    // A weapon buy started while the party is idle in this town keeps going.
    // A core-scroll errand keeps going too: the mage accepted, said so, and walks the trip.
    const bool partyTown = PChar != nullptr && bot.shop->partyTown && PChar->PParty != nullptr && PChar->loc.zone != nullptr &&
                           PChar->getZone() == bot.shop->zone;
    const bool partyErrand = bot.shop->partyErrand;
    // A wage sell may leave a bot party between pulls. A real player's party ends a cross-zone one.
    // A town buy (partyTown) and the first-spell errand still finish. coreShopTrip covers the tick
    // before notePlayerFollow can stamp partyErrand, and a party whose leader is still a bot.
    // The leader of a party with another PC does not take that walk: the party would follow.
    const bool coreLeave = coreShopTrip(bot) && !leadsFieldParty(PChar);
    const bool inParty   = PChar != nullptr && PChar->PParty != nullptr;
    // isDead reads PAI once hp is above 0 and the status is not Disappear. 0 HP with no AI is still dead.
    // think returns on Disappear before this runs, so a zone is not ended here.
    WageDeadFacts deadFacts;
    if (PChar != nullptr)
    {
        deadFacts.hasChar   = true;
        deadFacts.hp        = PChar->health.hp;
        deadFacts.disappear = PChar->status == xi::Status::Disappear;
        deadFacts.hasPai    = PChar->PAI != nullptr;
        deadFacts.paiDead   = deadFacts.hasPai && PChar->isDead();
    }
    const bool deadNow = wageCharDead(deadFacts);
    WageEndFacts   end;
    end.wage        = bot.shop->wage;
    end.partyErrand = partyErrand;
    end.partyTown   = partyTown;
    end.coreLeave   = coreLeave;
    end.inParty     = inParty;
    end.realPlayer  = inParty && partyHasRealPlayer(PChar->PParty);
    end.withPlayer  = bot.withPlayer;
    end.helpRole    = playerHelpRole(bot);
    end.headingOut  = bot.headingOut;
    end.returning   = bot.returnUntil != timer::time_point{};
    end.dead        = deadNow;
    // think calls onShopTrip from paths that return before its own wage-end block. The same
    // reason has to win here, or a withPlayer or help-role trip keeps walking.
    const char* wageWhy      = wageEndReason(end);
    const bool  wageRealParty = wageWhy != nullptr;
    // A walk for a saving goal that began alone ends on joining, like any other solo trip.
    const bool  wageBotParty  = bot.shop->wage && !wageRealParty && PChar != nullptr && PChar->PParty != nullptr && !savingTrip(*bot.shop);
    if (PChar == nullptr || bot.citizen || deadNow || wageRealParty ||
        (PChar != nullptr && PChar->PParty != nullptr && !partyTown && !partyErrand && !wageBotParty))
    {
        const bool  dead = deadNow;
        const char* why  = "stopped";
        // A living non-wage party stop still says joined a party or left the town, even if the bot
        // has also died. A wage trip names its own reason: died, joined a party, with a player, helping.
        if (wageWhy != nullptr)
        {
            why = wageWhy;
        }
        else if (dead && (!inParty || wageBotParty))
        {
            why = "died";
        }
        else if (PChar != nullptr && PChar->PParty != nullptr)
        {
            why = bot.shop->partyTown ? "left the town" : "joined a party";
        }
        noteShopStop(bot, why);
        return false;
    }
    if (tick >= bot.shop->until)
    {
        noteShopStop(bot, "too long");
        return false;
    }
    // Same zone or a zone change: a live meet owns this tick. The walk below used to
    // return true before onPartyMeet whenever the vendor was already in this zone.
    if (meetErrandWaits(bot, "shop"))
    {
        noteShopStop(bot, "meet");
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
    if (playerTalking(bot) || (PChar->PAI->IsEngaged()))
    {
        return true;
    }

    auto& trip = *bot.shop;
    if (PChar->getZone() != trip.zone)
    {
        if (PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
        {
            if (coreShopTrip(bot))
            {
                clearMoveSwap(PChar->id);
            }
            if (moveFreeOn())
            {
                const auto step = routeFree(PChar, trip.zone, trip.spot, "shop", tick, &bot, &packets);
                if (step == RouteMove::Kept)
                {
                    noteShopStop(bot, "meet");
                    return false;
                }
                if (step == RouteMove::Failed)
                {
                    noteShopStop(bot, "no path");
                    bot.shopCrossAfter = tick + std::chrono::minutes(3);
                    return false;
                }
                if (step == RouteMove::Moving || step == RouteMove::Zoning || step == RouteMove::Arrived)
                {
                    noteShopStart(bot, tick);
                }
                if (step != RouteMove::Arrived)
                {
                    return true;
                }
            }
            else
            {
                if (meetErrandWaits(bot, "shop"))
                {
                    noteShopStop(bot, "meet");
                    return false;
                }
                if (travel(PChar, trip.zone, trip.spot, "shop") == TravelResult::Moved)
                {
                    noteShopStart(bot, tick);
                }
                return true;
            }
        }
        else
        {
            return true;
        }
    }

    if (trip.npcId == 0)
    {
        if (auto* PFound = findNpc(PChar, trip.npcName); PFound != nullptr)
        {
            trip.npcId     = PFound->id;
            trip.npcTargid = PFound->targid;
        }
    }
    auto* PNpc = trip.npcId != 0 ? dynamic_cast<CNpcEntity*>(PChar->GetEntity(trip.npcTargid, TYPE_NPC)) : nullptr;
    if (PNpc != nullptr && PNpc->id != trip.npcId)
    {
        PNpc = nullptr;
    }
    const bool  regine = trip.npcName == "Regine";
    const float near   = regine ? kRegineNear : kShopNear;
    const auto  at     = PNpc != nullptr ? PNpc->loc.p : trip.spot;
    if (distance(PChar->loc.p, at) > near)
    {
        walkTo(PChar, at, regine ? kRegineWalk : 4.0f, tick, trip.npcName.empty() ? "a shop" : trip.npcName.c_str(), &bot, &packets);
        noteShopStart(bot, tick);
        return true;
    }
    if (PNpc == nullptr)
    {
        ShowInfoFmt("bots: {} skips shopping: no vendor", bot.name);
        bot.shopNoSell = true;
        trip.stopLogged = true;
        releaseShop(bot);
        return false;
    }
    noteShopStart(bot, tick);
    if (regine)
    {
        const auto dist = distance(PChar->loc.p, PNpc->loc.p);
        if (bot.doorWait != 0 || PChar->status != xi::Status::Normal)
        {
            noteRegine(bot, 1, "door", -1, -1, bot.doorWait, dist);
            return true;
        }
        auto* live = regineLive(PChar);
        if (live == nullptr || live->id != PNpc->id || PNpc->look.size == static_cast<uint16>(MODEL_DOOR))
        {
            noteRegine(bot, 2, "no npc", -1, -1, PNpc->id, dist);
            if (live != nullptr)
            {
                trip.regineMissing = {};
                trip.npcId         = live->id;
                trip.npcTargid     = live->targid;
                walkTo(PChar, live->loc.p, kRegineWalk, tick, "Regine", &bot, &packets);
                return true;
            }
            // Not the door, and not Regine. menuTalked is the talk retry, so a stale one must not end this.
            // Only an unbroken run of misses counts: a miss earlier in the trip (then a walk, a door wait, or
            // Regine found) starts the 10 s over.
            if (trip.regineMissing == timer::time_point{} || tick - trip.regineMissSeen > std::chrono::seconds(2))
            {
                trip.regineMissing = tick;
            }
            trip.regineMissSeen = tick;
            if (tick >= trip.regineMissing + std::chrono::seconds(10))
            {
                noteRegine(bot, 10, "give up", -1, -1, PNpc->id, dist);
                noteShopStop(bot, "menu");
                return false;
            }
            return true;
        }
        trip.regineMissing = {};
        PNpc = live;
        if (distance(PChar->loc.p, PNpc->loc.p) > kRegineNear)
        {
            noteRegine(bot, 3, "walk", -1, -1, PNpc->id, distance(PChar->loc.p, PNpc->loc.p));
            walkTo(PChar, PNpc->loc.p, kRegineWalk, tick, "Regine", &bot, &packets);
            return true;
        }
    }
    PChar->PAI->PathFind->Clear();
    PChar->PAI->PathFind->LookAt(PNpc->loc.p);
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
        return true;
    }
    if (PChar->isInEvent())
    {
        const auto eventId = PChar->currentEvent != nullptr ? PChar->currentEvent->eventId : 0;
        if (regine)
        {
            const auto dist = distance(PChar->loc.p, PNpc->loc.p);
            // Option 0 or 1 opens the page. Option 2 would accept Flyers for Regine, so it is never sent.
            if (eventId == 510 && trip.phase < 2 && regineCutscene(PChar))
            {
                const auto opt = static_cast<int>(regineOption(trip));
                endEvent(bot, packets, PChar, static_cast<uint32>(opt));
                trip.opened = true;
                trip.phase  = 2;
                noteRegine(bot, 4, "option", eventId, opt, PNpc->id, dist);
                return true;
            }
            // csid 603 completes Flyers on every option. Abort only that one, the same way stopShopTrip does.
            if (eventId == 603 && regineCutscene(PChar))
            {
                noteRegine(bot, 5, "flyers", eventId, -1, PNpc->id, dist);
                abortOpenEvent(PChar);
                noteShopStop(bot, "menu");
                return false;
            }
            // Any other event that opened on the way, including a 510 page that stayed open. Don't abort it
            // and don't send an option. The trip is over; the usual event path finishes the cutscene.
            noteRegine(bot, 6, "other", eventId, -1, PNpc->id, dist);
            noteShopStop(bot, "menu");
            return false;
        }
        endEvent(bot, packets, PChar);
        return true;
    }
    if (!trip.opened)
    {
        // Talk is what fills a direct shop. Regine's packet is handled before this returns, so event 510
        // is already current when the talk landed.
        const auto dist = distance(PChar->loc.p, PNpc->loc.p);
        sendTalk(bot, packets, PNpc);
        trip.opened = true;
        trip.phase  = 1;
        if (regine)
        {
            const int ev = PChar->isInEvent() && PChar->currentEvent != nullptr ? PChar->currentEvent->eventId : -1;
            noteRegine(bot, 7, "talk", ev, -1, PNpc->id, dist);
            if (ev == 510 && regineCutscene(PChar))
            {
                const auto opt = static_cast<int>(regineOption(trip));
                endEvent(bot, packets, PChar, static_cast<uint32>(opt));
                trip.phase = 2;
                noteRegine(bot, 4, "option", ev, opt, PNpc->id, dist);
                return true;
            }
            trip.menuTalked  = tick;
            trip.menuRetried = false;
            return true;
        }
        if (PChar->isInEvent())
        {
            endEvent(bot, packets, PChar);
        }
        // Buy on this tick. Waiting one tick left the menu closed and the packet was refused, with no stop line.
        if (!trip.selling && PChar->Container != nullptr && PChar->Container->getExSize() > 0)
        {
            return buyOne(bot, packets, PChar);
        }
        return true;
    }
    if (regine && trip.phase < 2)
    {
        const auto dist = distance(PChar->loc.p, PNpc->loc.p);
        // Drifted back to the door. Walk in again. That is not the retry.
        if (dist > kRegineNear)
        {
            noteRegine(bot, 3, "walk", -1, -1, PNpc->id, dist);
            walkTo(PChar, PNpc->loc.p, kRegineWalk, tick, "Regine", &bot, &packets);
            return true;
        }
        if (trip.menuTalked == timer::time_point{})
        {
            trip.menuTalked = tick;
        }
        if (tick < trip.menuTalked + std::chrono::seconds(5))
        {
            const int ev = PChar->isInEvent() && PChar->currentEvent != nullptr ? PChar->currentEvent->eventId : -1;
            noteRegine(bot, 8, "wait", ev, -1, PNpc->id, dist);
            return true;
        }
        if (!trip.menuRetried)
        {
            sendTalk(bot, packets, PNpc);
            trip.menuRetried = true;
            trip.menuTalked  = tick;
            const int ev = PChar->isInEvent() && PChar->currentEvent != nullptr ? PChar->currentEvent->eventId : -1;
            noteRegine(bot, 9, "retry", ev, -1, PNpc->id, dist);
            if (ev == 510 && regineCutscene(PChar))
            {
                const auto opt = static_cast<int>(regineOption(trip));
                endEvent(bot, packets, PChar, static_cast<uint32>(opt));
                trip.phase = 2;
                noteRegine(bot, 4, "option", ev, opt, PNpc->id, dist);
            }
            return true;
        }
        noteRegine(bot, 10, "give up", -1, -1, PNpc->id, dist);
        noteShopStop(bot, "menu");
        return false;
    }
    if (trip.selling)
    {
        return sellOne(bot, packets, PChar);
    }
    return buyOne(bot, packets, PChar);
}

// Close the vendor menu and drop the trip. A zone-line walk is ended by the caller.
void stopShopTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const char* reason)
{
    if (!bot.shop)
    {
        return;
    }
    if (PChar != nullptr)
    {
        // csid 603 completes Flyers for Regine on every option, so it is aborted. csid 510's option 0
        // opens the page again. Any other shop menu still ends with option 0. Her shop name is not
        // enough: the same event ids in another zone belong to a different NPC.
        if (PChar->isInEvent() && regineCutscene(PChar))
        {
            abortOpenEvent(PChar);
        }
        else
        {
            endEvent(bot, packets, PChar);
        }
        if (PChar->Container != nullptr)
        {
            PChar->Container->Clean();
        }
        PChar->guildShopNpc_.clean();
    }
    noteShopStop(bot, reason != nullptr ? reason : "stopped");
}

auto bazaarCanReach(const Bot& bot, CCharEntity* PChar) -> bool;

// Stacks a vendor would take. Each one is one inventory slot.
auto sellableSlots(const Bot& bot, CCharEntity* PChar) -> int
{
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return -1;
    }
    int n = 0;
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (PItem != nullptr && !keepItem(bot, PChar, PItem))
        {
            ++n;
        }
    }
    return n;
}

// The inputs of sellableSlots that change tick to tick: every bag slot (id, quantity, bazaar price,
// busy), the free-slot count, and the Bot fields keepItem reads. A match means a rescan would give the
// same "not worth it" answer, short of the slower inputs (craft level, learned spells, AH state), which
// kSellRescan re-reads.
auto sellFingerprint(const Bot& bot, CCharEntity* PChar, const int room) -> uint64
{
    uint64 h   = 1469598103934665603ull;
    auto   mix = [&h](const uint64 v)
    {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        h *= 1099511628211ull;
    };
    mix(static_cast<uint64>(room));
    mix((static_cast<uint64>(bot.wantedItem) << 32) | (static_cast<uint64>(bot.farmItem) << 16) | bot.farmGoal);
    mix((static_cast<uint64>(bot.job) << 24) | (static_cast<uint64>(PChar->GetMLevel()) << 16) | (static_cast<uint64>(bot.activity) << 3) |
        (static_cast<uint64>(bot.egFarm) << 2) | (static_cast<uint64>(bot.townBazaar) << 1) | static_cast<uint64>(bot.bazaarOffer));
    if (auto* PBag = PChar->getStorage(xi::Container::Inventory); PBag != nullptr)
    {
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            if (const auto* PItem = PBag->GetItem(slot); PItem != nullptr)
            {
                mix((static_cast<uint64>(slot) << 48) | (static_cast<uint64>(PItem->getID()) << 32) | PItem->getQuantity());
                mix((static_cast<uint64>(PItem->getCharPrice()) << 1) | static_cast<uint64>(PItem->isBusy()));
            }
        }
    }
    return h;
}

auto wageSeller(const uint32 charId) -> bool
{
    return gWageSellers.contains(charId);
}

auto partyWageTaken(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member != nullptr && member->id != PChar->id && gWageSellers.contains(member->id))
        {
            return true;
        }
    }
    return false;
}

// The leader leaving the camp zone pulls the party along. A member can go. A solo leader can go.
auto leadsFieldParty(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar)
    {
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member != nullptr && member != PChar && member->objtype == TYPE_PC)
        {
            return true;
        }
    }
    return false;
}

auto wageWindow(const Bot& bot, const timer::time_point tick) -> bool
{
    const auto sec = static_cast<uint32>(std::chrono::duration_cast<std::chrono::seconds>(tick.time_since_epoch()).count());
    return (bot.charId % kWageSlot) == (sec % kWageSlot);
}

// The next core scroll, or the next bronze piece. Cached for a minute at this purse, job, and level.
// A learned scroll, or a cleared earmark, does not keep that answer.
void refreshWage(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    const auto gil   = gilOf(PChar);
    const auto job   = static_cast<uint8>(PChar->GetMJob());
    const auto level = PChar->GetMLevel();
    const auto learned = [&](const uint16 item) -> bool
    {
        if (item <= kScrollBase)
        {
            return false;
        }
        const auto spellId = static_cast<uint16>(item - kScrollBase);
        return spellId < MAX_SPELL_ID && charutils::hasSpell(PChar, spellId) != 0;
    };
    const auto remember = [&]()
    {
        bot.wageGil   = gil;
        bot.wageJob   = job;
        bot.wageLevel = level;
        bot.wageUntil = tick + std::chrono::minutes(1);
    };
    // Saving goals (Sleep, Cure II): before the earmark and the cached answer, both of which a bot can bring along into a party.
    const bool inParty = PChar->PParty != nullptr;
    const auto mayWalk = [&](const uint16 item) { return healergoal::wageMayWalk(savingGoals(), inParty, item); };
    const bool sleepShort = partySleepFixOn() && bot.coreFundItem == sleepfix::kSleepScroll && !sleepfix::covers(gil, sleepfix::kSleepPrice);
    if (!sleepShort && mayWalk(bot.coreFundItem) && bot.coreFundItem != 0 && bot.coreFund != 0 && gilAboveFloor(PChar) >= bot.coreFund && !learned(bot.coreFundItem) &&
        (bronzePiece(bot.coreFundItem) || bot.coreFundItem > kScrollBase))
    {
        bot.wageItem   = bot.coreFundItem;
        bot.wagePrice  = bot.coreFund;
        bot.wageAfford = true;
        remember();
        return;
    }
    if (mayWalk(bot.wageItem) && tick < bot.wageUntil && bot.wageGil == gil && bot.wageJob == job && bot.wageLevel == level && !learned(bot.wageItem))
    {
        return;
    }
    bot.wageItem   = 0;
    bot.wagePrice  = 0;
    bot.wageAfford = false;
    remember();

    const bool poor = smallPurseOn() && gil < kOldReserve;
    const auto cap  = poor ? gilAboveFloor(PChar) : earlySpend(PChar);
    const auto core = chooseCore(bot, PChar, false, tick);
    if (core.unread)
    {
        return;
    }
    const bool sleepBuy = core.spell == sleepfix::kSleep;
    const bool goal     = healergoal::isGoal(healerSpellGoalsOn(), core.item);
    if (!mayWalk(core.item))
    {
        return;
    }
    if (core.price > 0 && core.item != 0 && core.zone != 0)
    {
        bot.wageItem  = core.item;
        bot.wagePrice = core.price;
        const bool fundBuy = bot.coreFundItem == core.item && bot.coreFund != 0 && core.price <= bot.coreFund && gilAboveFloor(PChar) >= core.price;
        bot.wageAfford     = fundBuy || (cap > 0 && core.price <= cap) || (goal && healergoal::canPay(gilAboveFloor(PChar), core.price));
        if (sleepBuy)
        {
            bot.wagePrice  = sleepfix::sleepNeed(core.price);
            bot.wageAfford = sleepfix::covers(gilOf(PChar), core.price);
        }
        return;
    }
    if (const auto gap = unpaidBronze(PChar, false); gap.item != 0)
    {
        bot.wageItem   = gap.item;
        bot.wagePrice  = gap.price;
        bot.wageAfford = false;
        return;
    }
    if (const auto item = oneArmour(PChar, false); bronzePiece(item) && charutils::getItemCount(PChar, item) == 0)
    {
        const auto price = openPrice(PChar, item, false);
        if (price != 0)
        {
            bot.wageItem   = item;
            bot.wagePrice  = price;
            bot.wageAfford = cap > 0 && price <= cap;
        }
    }
}

// The facts wageCanStartNow reads. shopWageIfNeeded and wageSellReady both go through that function.
// Zoning (Disappear, Shutdown) is a delay, folded into dead, not a bad status: the pile stays while
// the bot is between zones. Any other status that is not Normal will not start a sell.
auto fillWageCanStart(const Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> WageCanStart
{
    WageCanStart facts;
    facts.wageOn   = gilWageOn();
    facts.shopping = shoppingOn();
    facts.hasChar  = PChar != nullptr && PChar->loc.zone != nullptr;
    facts.citizen  = bot.citizen;
    facts.onTrip   = bot.shop.has_value();
    facts.priced   = bot.wagePrice > 0;
    facts.afford   = bot.wageAfford;
    facts.stagger  = !wageWindow(bot, tick);
    if (!facts.hasChar)
    {
        return facts;
    }
    facts.realParty      = PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty);
    facts.partyWageTaken = partyWageTaken(PChar);
    facts.busy           = bot.fishing || bot.crafting || bot.gather || bot.bazaar || auctionBusy(bot) || bot.mission || bot.hourglass;
    facts.inParty        = PChar->PParty != nullptr;
    facts.withPlayer     = bot.withPlayer;
    facts.playerFollow   = bot.playerFollowParty != 0;
    facts.helpRole       = playerHelpRole(bot);
    facts.headingOut     = bot.headingOut;
    facts.returning      = bot.returnUntil != timer::time_point{};
    const bool zoning    = PChar->status == xi::Status::Disappear || PChar->status == xi::Status::Shutdown;
    facts.badStatus      = PChar->status != xi::Status::Normal && !zoning;
    facts.noAi           = PChar->PAI == nullptr;
    facts.engaged        = !facts.noAi && PChar->PAI->IsEngaged();
    facts.inEvent        = PChar->isInEvent();
    // isDead reads PAI when hp is above 0 and the status is not Disappear. noAi skips that call.
    facts.dead = !facts.noAi && (PChar->health.hp <= 0 || PChar->status == xi::Status::Disappear || PChar->isDead());
    facts.bronzeInBag = bot.wageItem != 0 && bronzePiece(bot.wageItem) && charutils::getItemCount(PChar, bot.wageItem) > 0;
    return facts;
}

// The best ordinary vendor, or -1. The wage sell and wageSellReady share it.
auto bestVendor(CCharEntity* PChar) -> int
{
    int best  = -1;
    int score = 0;
    for (uint16 vendor = 0; vendor < std::size(shops::kVendors); ++vendor)
    {
        const auto& row = shops::kVendors[vendor];
        if (pastShop(row.zone) || vendorUnreached(PChar, row) || menuVendor(row) || row.guild != 0 || row.count == 0)
        {
            continue;
        }
        const auto sc = vendorScore(PChar, row);
        if (best < 0 || sc < score)
        {
            best  = static_cast<int>(vendor);
            score = sc;
        }
    }
    return best;
}

// Whether a wage sell could start, ignoring the one-second stagger and the other short delays.
// useFingerprint counts the short rescan. The purge hold passes false: a five second rescan must
// not delete the pile, and hashing the bag on that path is wasted.
auto wageSellReady(const Bot& bot, CCharEntity* PChar, const timer::time_point tick, const bool useFingerprint) -> bool
{
    // Fight, death, event, a missing AI, the stagger, and a bronze id are cleared before
    // wageCanStartNow. restock runs before think, so the cached id can still be a piece the
    // refresh is about to replace. Dropping the hold on that tick would delete the pile.
    WageCanStart facts = wageHoldFacts(fillWageCanStart(bot, PChar, tick));
    if (!facts.hasChar)
    {
        return wageCanStartNow(facts);
    }
    // Party, price, and errand checks do not need the bag. The vendor walk is later still.
    facts.sellable   = true;
    facts.worthNear  = true;
    facts.vendor     = true;
    facts.worthCross = true;
    if (!wageCanStartNow(facts))
    {
        return false;
    }
    const auto room    = freeRoom(PChar);
    const bool backoff = tick < bot.shopSellAfter;
    WageScanFacts scan;
    scan.useFingerprint = useFingerprint;
    scan.backoff        = backoff;
    scan.haveRoom       = room >= 0;
    if (wageScansFingerprint(scan) && bot.shopSellScan != timer::time_point{} && tick < bot.shopSellScan + kSellRescan &&
        sellFingerprint(bot, PChar, room) == bot.shopSellSeen)
    {
        facts.fingerprintBackoff = true;
    }
    facts.sellable = sellableSlots(bot, PChar) > 0;
    const auto value = surplusValue(bot, PChar);
    const auto above = gilAboveFloor(PChar);
    facts.worthNear  = wageSaleCovers(value, bot.wagePrice, above, false);
    facts.vendor     = true;
    facts.worthCross = true;
    if (!wageCanStartNow(facts))
    {
        return false;
    }
    const int  best  = bestVendor(PChar);
    facts.vendor     = best >= 0;
    const bool cross = facts.vendor && static_cast<uint16>(PChar->getZone()) != shops::kVendors[static_cast<uint16>(best)].zone;
    facts.blockedLeader = facts.vendor && leadsFieldParty(PChar) && cross;
    facts.crossBackoff  = facts.vendor && moveFreeOn() && tick < bot.shopCrossAfter && cross;
    facts.worthCross    = facts.vendor && wageSaleCovers(value, bot.wagePrice, above, cross);
    return wageCanStartNow(facts);
}

auto shopWageIfNeeded(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!gilWageOn() || !shoppingOn() || PChar == nullptr || bot.shop || bot.citizen)
    {
        return false;
    }
    if (PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty))
    {
        return false;
    }
    if (bot.fishing || bot.crafting || bot.gather || bot.bazaar || auctionBusy(bot) || bot.mission || bot.hourglass)
    {
        return false;
    }
    // The sell decision is wageCanStartNow, which refuses these with or without a party. The buy
    // below does not call it. Refuse the buy here too, or the trip is left set and never walked.
    if (bot.withPlayer || playerHelpRole(bot))
    {
        return false;
    }
    if (PChar->PAI == nullptr || PChar->PAI->IsEngaged() || PChar->isDead() || PChar->isInEvent() || PChar->status != xi::Status::Normal)
    {
        return false;
    }
    if (bot.coreFundItem != 0)
    {
        clearStaleCoreFund(bot, PChar, tick);
    }

    refreshWage(bot, PChar, tick);
    if (bot.wageItem == 0 || bot.wagePrice == 0)
    {
        return false;
    }

    // The minute cache can still name a bronze piece that landed in the bag since. Do not sell for a second one.
    // Before the stagger, so wageSellReady sees the same price on the ticks in between.
    if (bronzePiece(bot.wageItem) && charutils::getItemCount(PChar, bot.wageItem) > 0)
    {
        bot.wageUntil = {};
        refreshWage(bot, PChar, tick);
        if (bot.wageItem == 0 || bot.wagePrice == 0 || (bronzePiece(bot.wageItem) && charutils::getItemCount(PChar, bot.wageItem) > 0))
        {
            return false;
        }
    }

    // Another member is already out. The sell decision repeats this. The buy below does not
    // call wageCanStartNow, so it has to be refused here too.
    if (partyWageTaken(PChar))
    {
        return false;
    }
    // A failed early buy waits on earlyBuyAt. A refused or "not worth it" sell waits on shopSellAfter.
    // A dry wage sell waits on wageSellHoldUntil. The buy branch does not read that hold.
    if (bot.wageAfford)
    {
        if (tick < bot.earlyBuyAt)
        {
            return false;
        }
    }
    else if (wageHoldBlocksSell(tick < bot.wageSellHoldUntil, false) || tick < bot.shopSellAfter)
    {
        return false;
    }

    const auto tripStarted = [&]()
    {
        bot.shopSellAfter = {};
        bot.shopSellScan  = {};
    };

    if (bot.wageAfford)
    {
        // Spread starts so a camp, and a zone of solos, do not walk out on the same tick.
        if (!wageWindow(bot, tick))
        {
            return false;
        }
        // The leader leaving the zone pulls the party. Decide that before a trip exists: releasing one
        // that never started is an early buy, and that sets earlyBuyAt for a minute, every window.
        const bool lead = leadsFieldParty(PChar);
        if (lead)
        {
            uint32 shelfPrice = 0;
            uint16 shelfZone  = 0;
            if (!supplyShelf(PChar, bot.wageItem, shelfPrice, shelfZone, false) || static_cast<uint16>(PChar->getZone()) != shelfZone)
            {
                return false;
            }
        }
        const std::vector<ShopBuy> wants{ ShopBuy{ bot.wageItem, 1 } };
        uint16                     unsold = 0;
        if (!shopForSupplies(bot, PChar, wants, unsold, true, false, lead, true, bot.wagePrice) || !bot.shop)
        {
            if (healergoal::isGoal(healerSpellGoalsOn(), bot.wageItem) && bot.coreFundItem == bot.wageItem)
            {
                clearCoreFund(bot); // no walk started, so nothing is set aside
            }
            return false;
        }
        bot.shop->wage = true;
        gWageSellers.insert(bot.charId);
        stretchForeignTrip(bot, PChar, tick);
        tripStarted();
        return true;
    }

    // Same decision wageSellReady uses. The hold clears the short delays; a start does not.
    // The stagger is one of those facts. Asking before the bag scan keeps an idle camp from
    // pricing every stack on every tick, and the answer is still wageCanStartNow.
    WageCanStart facts = fillWageCanStart(bot, PChar, tick);
    facts.sellable     = true;
    facts.worthNear    = true;
    facts.vendor       = true;
    facts.worthCross   = true;
    if (facts.stagger)
    {
        return wageCanStartNow(facts);
    }
    const auto room    = freeRoom(PChar);
    const bool backoff = tick < bot.shopSellAfter;
    WageScanFacts scan;
    scan.useFingerprint = true;
    scan.backoff        = backoff;
    scan.haveRoom       = room >= 0;
    if (wageScansFingerprint(scan) && bot.shopSellScan != timer::time_point{} && tick < bot.shopSellScan + kSellRescan &&
        sellFingerprint(bot, PChar, room) == bot.shopSellSeen)
    {
        facts.fingerprintBackoff = true;
    }
    if (!wageCanStartNow(facts))
    {
        return false;
    }
    const auto freeing = sellableSlots(bot, PChar);
    if (freeing < 1)
    {
        if (!backoff && freeing >= 0 && room >= 0)
        {
            bot.shopSellAfter = tick + kSellWait;
            bot.shopSellSeen  = sellFingerprint(bot, PChar, room);
            bot.shopSellScan  = tick;
        }
        return false;
    }
    const auto value = surplusValue(bot, PChar);
    const auto above = gilAboveFloor(PChar);
    facts.sellable   = true;
    facts.worthNear  = wageSaleCovers(value, bot.wagePrice, above, false);
    const int best   = bestVendor(PChar);
    facts.vendor     = best >= 0;
    const bool cross = facts.vendor && static_cast<uint16>(PChar->getZone()) != shops::kVendors[static_cast<uint16>(best)].zone;
    facts.blockedLeader = facts.vendor && leadsFieldParty(PChar) && cross;
    facts.crossBackoff  = facts.vendor && moveFreeOn() && tick < bot.shopCrossAfter && cross;
    facts.worthCross    = facts.vendor && wageSaleCovers(value, bot.wagePrice, above, cross);
    if (!wageCanStartNow(facts))
    {
        return false;
    }
    beginTrip(bot, PChar, static_cast<uint16>(best), true, tick);
    if (!bot.shop)
    {
        return false;
    }
    bot.shop->wage      = true;
    bot.shop->fundGil   = bot.wagePrice;
    bot.shop->fundItem  = bot.wageItem;
    bot.shop->fundJob   = static_cast<uint8>(PChar->GetMJob());
    bot.shop->fundLevel = PChar->GetMLevel();
    gWageSellers.insert(bot.charId);
    stretchForeignTrip(bot, PChar, tick);
    bot.shopSellAfter = {};
    bot.shopSellScan  = {};
    return true;
}

void dropWageSeller(const uint32 charId)
{
    gWageSellers.erase(charId);
}

namespace
{

// Bots lent to real players: a crafter holds a customer's materials. They sell nothing.
auto lentBot(const Bot& bot) -> bool
{
    return crafterBot(bot) || sageBot(bot) || isSageChar(bot.charId) || fillerBot(bot) || (haremOn() && bot.haremBot);
}

auto pieceOf(const CItemEquipment* PItem) -> sellloot::Piece
{
    sellloot::Piece out;
    out.slots   = PItem->getEquipSlotId();
    out.level   = PItem->getReqLvl();
    out.defense = PItem->getModifier(xi::Mod::DEF);
    // Latent effects, pet bonuses and a use of its own count as a bonus too.
    out.plain = PItem->latentList.empty() && PItem->petModList.empty() && !PItem->isType(ITEM_USABLE) &&
                std::ranges::all_of(PItem->modList, [](const auto& mod) { return mod.getModID() == xi::Mod::DEF; });
    if (const auto* PWeapon = dynamic_cast<const CItemWeapon*>(PItem); PWeapon != nullptr && !PItem->IsShield())
    {
        out.skill  = static_cast<int>(PWeapon->getSkillType());
        out.damage = PWeapon->getDamage();
        out.delay  = PWeapon->getBaseDelay();
        // A grip or an instrument is not judged by damage.
        out.plain = out.plain && out.skill != 0 && out.damage > 0;
    }
    return out;
}

// SELL_LOOT 3: no job this bot uses wears the piece, or it holds a better one for each that does.
auto spareGear(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    const auto* PEquip = dynamic_cast<const CItemEquipment*>(PItem);
    auto*       PBag   = PChar->getStorage(xi::Container::Inventory);
    if (PEquip == nullptr || PBag == nullptr)
    {
        return false;
    }
    const auto race = PChar->look.race;
    const auto mine = pieceOf(PEquip);

    sellloot::GearFacts gear;
    gear.odd    = PEquip->getILvl() != 0 || PEquip->getRemoveSlotId() != 0 || PEquip->hasFlag(xi::ItemFlag::GmOnly);
    gear.stacks = PEquip->getStackSize() > 1;
    constexpr uint16 kPairs = (1u << SLOT_EAR1) | (1u << SLOT_EAR2) | (1u << SLOT_RING1) | (1u << SLOT_RING2);
    gear.useful = PItem->isType(ITEM_WEAPON) || (mine.slots & kPairs) != 0 ? 2 : 1;

    std::vector<std::pair<const CItemEquipment*, sellloot::Piece>> held;
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PHave = PBag->GetItem(slot);
        if (PHave == nullptr || PHave == PItem)
        {
            continue;
        }
        const auto* POther = dynamic_cast<const CItemEquipment*>(PHave);
        if (POther == nullptr)
        {
            continue;
        }
        bool worn = false;
        for (uint8 eq = 0; eq < EquipSlotCount; ++eq)
        {
            worn = worn || PChar->getEquip(static_cast<SLOTTYPE>(eq)) == PHave;
        }
        if (PHave->getID() == PItem->getID())
        {
            gear.copies = static_cast<uint8>(gear.copies + (worn || slot < PItem->getSlotID() ? 1 : 0));
            continue;
        }
        held.emplace_back(POther, pieceOf(POther));
    }

    // Every job with a level past 1, the current pair, the card's and the plan's.
    std::vector<sellloot::Wear> jobs;
    for (uint8 id = 1; id < MAX_JOBTYPE; ++id)
    {
        if (static_cast<xi::Job>(id) == xi::Job::MON)
        {
            continue;
        }
        const bool current = id == static_cast<uint8>(PChar->GetMJob()) || id == static_cast<uint8>(PChar->GetSJob());
        const bool wanted  = id == cardJobOf(bot) || id == bot.goalJob || id == bot.plan.home || id == bot.plan.support || id == bot.plan.start ||
                            id == bot.plan.extra[0] || id == bot.plan.extra[1];
        const auto level   = std::max<uint8>(PChar->jobs.job[id], current ? 1 : 0);
        if (!current && !wanted && level <= 1)
        {
            continue;
        }
        sellloot::Wear wear;
        wear.now   = wearHere(PEquip, id, level, race);
        wear.later = !wear.now && wearHere(PEquip, id, 99, race);
        wear.better = wear.now && std::ranges::any_of(held, [&](const auto& row)
                                                      { return wearHere(row.first, id, level, race) && sellloot::beats(row.second, mine); });
        jobs.push_back(wear);
    }
    if (!sellloot::gearSpare(gear, jobs))
    {
        return false;
    }
    // The plan is the dear question, so it is asked last.
    uint16 plan[16]{};
    playerPlan(bot, PChar, plan);
    gear.planned = std::ranges::find(plan, PItem->getID()) != std::end(plan);
    return sellloot::gearSpare(gear, jobs);
}

// One stack of what a quest or a mission asks for, or a trade's worth of what does not stack. The rest is loot.
auto questKeeps(CCharEntity* PChar, const CItem* PItem) -> bool
{
    const auto stack = PItem->getStackSize();
    return questitems::wanted(PItem->getID()) && !triptime::isGatherTool(PItem->getID()) && keepsFirst(PChar, PItem, sellloot::questNeed(stack), stack);
}

// Why a stack stays. Every sale and the purge go through this while SELL_LOOT is on.
// drop: the item is in the treasure pool, not in the bag. A craft that already holds its stack does not need one more.
auto lootKeepWhy(const Bot& bot, CCharEntity* PChar, const CItem* PItem, const bool drop = false) -> sellloot::Keep
{
    if (lentBot(bot))
    {
        return sellloot::Keep::Claimed;
    }
    const auto      id = PItem->getID();
    sellloot::Facts f;
    f.busy = PItem->isBusy();
    for (uint8 slot = 0; slot < EquipSlotCount; ++slot)
    {
        f.worn = f.worn || PChar->getEquip(static_cast<SLOTTYPE>(slot)) == PItem;
    }
    f.claimed   = PItem->getCharPrice() != 0 || auctionProtects(bot, PChar, PItem) || bazaarClaimed(bot, PChar, PItem);
    f.noSale    = PItem->hasFlag(xi::ItemFlag::NoSale);
    f.rare      = PItem->hasFlag(xi::ItemFlag::Rare);
    f.exclusive = PItem->hasFlag(xi::ItemFlag::Exclusive);
    f.linkshell = PItem->hasFlag(xi::ItemFlag::Linkshell) || PItem->isType(ITEM_LINKSHELL);
    f.quest     = questKeeps(PChar, PItem);
    f.wanted    = planKeeps(bot, PChar, PItem, timer::now()) || id == bot.wantedItem || id == bot.farmItem || id == bot.wantItem || id == bot.wantTool || id == bot.learnItem || id == bot.scrollOwedItem;
    f.isSigned  = !PItem->getSignature().empty();
    f.equipment = PItem->isType(ITEM_EQUIPMENT) || PItem->isType(ITEM_WEAPON);
    f.newScroll = keptScroll(PChar, PItem);
    f.category  = PItem->getAHCat();
    f.price     = PItem->getBasePrice();
    f.use       = id == 18731 || foodKept(PChar, PItem) || keepsGatherTool(PChar, PItem) || (tradeKept(id) && !bstFishToVendor(bot, PChar, PItem));
    // After rank 2 a mission bot trades crystals to its guard: the first stack of each waits for that.
    const bool rankCrystal = f.category == 35 && missionRankOn() && PChar->profile.rank[static_cast<uint8>(PChar->profile.nation)] >= 2 && keepsCrystalStack(PChar, PItem);
    f.craft                = rankCrystal || wageKeepsCraft(bot, PChar, PItem);
    if (drop && f.craft && charutils::getItemCount(PChar, id) >= std::max<uint32>(1, PItem->getStackSize()))
    {
        f.craft = false;
    }
    if (f.equipment && sellloot::keepWhy(f) == sellloot::Keep::Gear)
    {
        if (const auto* PEquip = dynamic_cast<const CItemEquipment*>(PItem); PEquip != nullptr)
        {
            f.augmented = PEquip->getAugment(0) != 0;
        }
        f.gearSpare = !f.augmented && spareGear(bot, PChar, PItem);
    }
    return sellloot::keepWhy(f);
}

auto lootKeeps(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    return PChar == nullptr || PItem == nullptr || lootKeepWhy(bot, PChar, PItem) != sellloot::Keep::Sell;
}

// The vendor for the surplus: in this zone, or the nearest one that may be walked to. Regine and the guilds buy nothing here.
auto lootVendor(CCharEntity* PChar, const bool hereOnly, const timer::time_point tick) -> int
{
    const auto now   = partyLocalMs(tick);
    int        best  = -1;
    int        score = 0;
    for (uint16 vendor = 0; vendor < std::size(shops::kVendors); ++vendor)
    {
        const auto& row = shops::kVendors[vendor];
        if (row.guild != 0 || row.count == 0 || menuVendor(row) || pastShop(row.zone) || (hereOnly && static_cast<uint16>(PChar->getZone()) != row.zone))
        {
            continue;
        }
        const auto crowd = sellloot::crowdAt(lootCrowd(), vendor, now);
        if (crowd >= sellloot::kCrowdMax || vendorUnreached(PChar, row))
        {
            continue;
        }
        const auto sc = vendorScore(PChar, row) + crowd * sellloot::kCrowdYalms;
        if (best < 0 || sc < score)
        {
            best  = vendor;
            score = sc;
        }
    }
    return best;
}

} // namespace

auto shopLootIfNeeded(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!sellLootOn() || !shoppingOn() || PChar == nullptr || PChar->loc.zone == nullptr || bot.shop || bot.citizen || tick < bot.lootSellAt)
    {
        return false;
    }
    // One look per bot in 30 seconds, each in its own second.
    if (!wageWindow(bot, tick))
    {
        return false;
    }
    if (bot.withPlayer || lentBot(bot) || playerHelpRole(bot) || bot.fishing || bot.crafting || bot.gather || bot.bazaar || auctionBusy(bot) || bot.mission ||
        bot.hourglass)
    {
        return false;
    }
    const bool inParty = PChar->PParty != nullptr;
    // A bot party only where it idles in a town. A camp is never left for this (PARTY_COHESION).
    if (inParty && (partyHasRealPlayer(PChar->PParty) || !inCity(PChar) || bot.headingOut || bot.returnUntil != timer::time_point{}))
    {
        return false;
    }
    if (PChar->PAI == nullptr || PChar->PAI->IsEngaged() || PChar->isDead() || PChar->isInEvent() || PChar->status != xi::Status::Normal)
    {
        return false;
    }
    const auto wait = [&](const std::int64_t ms) { bot.lootSellAt = tick + std::chrono::milliseconds(ms); };

    sellloot::GoFacts facts;
    facts.party       = inParty;
    facts.broke       = tick < bot.brokeUntil;
    const bool field  = bot.activitySpot.has_value() && (bot.activity == Activity::Solo || bot.activity == Activity::Seeking ||
                                                        bot.activity == Activity::Farm || bot.activity == Activity::Gather);
    facts.tied        = field || bot.toStarter || bot.partyMeet.has_value() || (moveFreeOn() && tick < bot.shopCrossAfter);
    auto best         = lootVendor(PChar, true, tick);
    facts.near        = best >= 0;
    if (!facts.near && (inParty || !facts.broke || facts.tied))
    {
        return false;
    }
    facts.slots = sellableSlots(bot, PChar);
    facts.value = facts.slots > 0 ? surplusValue(bot, PChar) : 0;
    const auto plan = sellloot::go(facts);
    if (plan == sellloot::Go::No)
    {
        wait(2LL * 60 * 1000);
        return false;
    }
    if (plan == sellloot::Go::Far)
    {
        best = lootVendor(PChar, false, tick);
        if (best < 0)
        {
            wait(2LL * 60 * 1000);
            return false;
        }
    }
    beginTrip(bot, PChar, static_cast<uint16>(best), true, tick);
    wait(plan == sellloot::Go::Far ? sellloot::kFarWaitMs : sellloot::kNearWaitMs);
    bot.lootRetryAt = tick + std::chrono::milliseconds(sellloot::kNearWaitMs);
    if (!bot.shop)
    {
        return false;
    }
    bot.shop->loot      = true;
    bot.shop->partyTown = inParty;
    bot.brokeUntil      = {};
    sellloot::noteCrowd(lootCrowd(), static_cast<uint16>(best), partyLocalMs(tick));
    return true;
}

auto lootForSale(const Bot& bot, CCharEntity* PChar) -> int
{
    return PChar != nullptr ? sellableSlots(bot, PChar) : 0;
}

auto lootDropSpare(const Bot& bot, CCharEntity* PChar, const uint16 itemId) -> bool
{
    const auto* PItem = xi::items::lookup(itemId);
    if (PChar == nullptr || PItem == nullptr || questitems::wanted(itemId))
    {
        return false;
    }
    // What it saves for, what its craft is short of, and the crystals of a rank mission it is on.
    const bool supply = bot.supply.item == itemId && bot.supply.source != 0 && bot.supply.source != kSupplyNone && timer::now() < bot.supply.until;
    const bool rank   = PItem->getAHCat() == 35 && (bot.rankHold || (bot.mission && bot.mission->rank));
    // An unlearned scroll is kept by lootKeepWhy (keptScroll needs SMALL_PURSE, and so does this switch). What the auction house
    // or the storehouse has a price for would be held back in the bag and count for nothing there, so it is not spare here.
    if (itemId == bot.coreFundItem || itemId == bot.wageItem || supply || rank || auctionHoldsReplaced(bot, PItem))
    {
        return false;
    }
    return lootKeepWhy(bot, PChar, PItem, true) == sellloot::Keep::Sell;
}

auto lootHeldValue(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> uint32
{
    if (PChar == nullptr || (bot.lootHeldAt == tick && tick != timer::time_point{}))
    {
        return PChar != nullptr ? bot.lootHeld : 0;
    }
    // Judging a whole bag is dear, so it is done when the bag changed, and once a minute for what the print does not see.
    const auto print = sellFingerprint(bot, PChar, freeRoom(PChar));
    if (print == bot.lootHeldBag && bot.lootHeldAt != timer::time_point{} && tick - bot.lootHeldAt < std::chrono::minutes(1))
    {
        return bot.lootHeld;
    }
    bot.lootHeld    = surplusValue(bot, PChar);
    bot.lootHeldBag = print;
    bot.lootHeldAt  = tick;
    return bot.lootHeld;
}

auto bazaarClaimed(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (sellLootOn() && PItem != nullptr && PItem->getCharPrice() == 0)
    {
        sellloot::ClaimFacts facts;
        facts.sitting = bot.egFarm || bot.townBazaar || bot.bazaar.has_value() || bot.activity == Activity::Bazaar;
        facts.offered = bot.bazaarOffer;
        facts.sat     = bot.bazaarSat;
        facts.expired = timer::now() >= bot.bazaarClaimUntil;
        facts.counter = bot.shop.has_value();
        if (!sellloot::bazaarClaims(facts))
        {
            return false;
        }
    }
    return bazaarProtects(bot, PChar, PItem);
}

auto lootSpared(const Bot& bot, CCharEntity* PChar, const CItem* PItem, uint32& value, bool& useful) -> bool
{
    value  = 0;
    useful = false;
    if (!sellLootOn() || PChar == nullptr || PItem == nullptr || lentBot(bot))
    {
        return false;
    }
    if (questKeeps(PChar, PItem))
    {
        return true;
    }
    const auto why = lootKeepWhy(bot, PChar, PItem);
    if (why == sellloot::Keep::Wanted)
    {
        return true;
    }
    // Seals and the like: no vendor takes them, so the purge does, as before.
    if (PItem->getBasePrice() == 0 || PItem->hasFlag(xi::ItemFlag::NoSale))
    {
        return false;
    }
    useful = why != sellloot::Keep::Sell;
    value = PItem->getBasePrice() * PItem->getQuantity();
    return true;
}

void noteLootDeleted(const uint32 value)
{
    if (sellLootOn())
    {
        ++gilHour().deleted;
        gilHour().deletedGil += value;
    }
}

void noteTravelGil(const sellloot::Hop kind, const uint32 gil, const bool partyTrip)
{
    if (sellLootOn())
    {
        gilHour().hop(kind, gil, partyTrip);
    }
}

void noteKeptGil(const uint32 gil, const bool forSpell)
{
    if (sellLootOn())
    {
        auto& kept = forSpell ? gilHour().keptSpell : gilHour().keptCap;
        ++kept.walks;
        kept.gil += gil;
    }
}

auto spellSavings(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> SpellSavings
{
    SpellSavings out;
    if (PChar == nullptr || bot.citizen || lentBot(bot) || !naturalMagicOn() || !smallPurseOn())
    {
        return out;
    }
    // No counter is asked for: which nation is third, a closed shop or a ferry fare changes by the hour, and the gil is still for the spell.
    const auto job = PChar->GetMJob();
    spellfund::Goals goals;
    goals.sleep     = partySleepFixOn() && (job == xi::Job::BLM || job == xi::Job::RDM) && castReady(PChar, sleepfix::kSleep) &&
                      !scrollHeld(bot, PChar, sleepfix::kSleep, tick);
    goals.cureIi    = healergoal::wants(healerSpellGoalsOn(), static_cast<uint8>(job)) && castReady(PChar, healergoal::kCureIi) &&
                      !scrollHeld(bot, PChar, healergoal::kCureIi, tick);
    goals.floor     = shopGilFloor();
    goals.shopPrice = static_cast<double>(settingOr<float>("main.SHOP_PRICE", 1.0f));
    out.need        = spellfund::need(goals);
    out.goal        = spellfund::goalName(goals);
    if (bot.shop && !bot.shop->selling)
    {
        const auto& trip = *bot.shop;
        const auto  lists = [&](const uint16 item) { return std::any_of(trip.line, trip.line + trip.count, [item](const ShopBuy& want) { return want.item == item; }); };
        auto        buys  = goals;
        buys.sleep        = goals.sleep && lists(sleepfix::kSleepScroll);
        buys.cureIi       = goals.cureIi && lists(healergoal::kScroll);
        out.buying        = spellfund::need(buys);
    }
    return out;
}

void noteGilHour(const Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    static timer::time_point next{};
    if (!sellLootOn())
    {
        return;
    }
    if (next == timer::time_point{})
    {
        next = tick + std::chrono::hours(1);
    }
    if (tick >= next)
    {
        ShowInfoFmt("{}", sellloot::hourLine(gilHour()));
        gilHour().clear();
        next = tick + std::chrono::hours(1);
    }
    if (PChar != nullptr && !bot.citizen && !lentBot(bot) && wageWindow(bot, tick))
    {
        gilHour().purse[bot.charId] = { sellloot::band(PChar->GetMLevel()), gilOf(PChar) };
    }
}

auto shopSellIfNeeded(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    tickprof::Span errand(tickprof::Part::Errand);
    if (shutOut(bot))
    {
        return false;
    }
    if (!shoppingOn() || PChar == nullptr || bot.shop || bot.citizen || PChar->PParty != nullptr || bot.fishing || bot.crafting || bot.gather ||
        auctionBusy(bot))
    {
        return false;
    }
    if (shopLootIfNeeded(bot, PChar, tick))
    {
        return true;
    }
    // The wage may leave a starter camp. The focus still blocks the ordinary full-bag sell below.
    // An unpaid price does not. The full-bag path is skipped only once the bag is full and a wage
    // sell can actually start (a vendor, no backoff, a pile worth the walk).
    if (gilWageOn() && shopWageIfNeeded(bot, PChar, tick))
    {
        return true;
    }
    // A sell walks to a city vendor and often hits the 20 minute cap. Under the focus it waits.
    if (soloFocusOn() && underSoloBand(static_cast<uint32>(PChar->GetMLevel())))
    {
        return false;
    }
    const auto room = freeRoom(PChar);
    if (room < 0)
    {
        return false;
    }
    // The attempt is stale once the bag has room, or once nothing is owed. Early returns below
    // (fingerprint, not worth, a cross-zone hold) never reach the gate, so leaving it set made the
    // next full bag fall through on the first tick.
    const bool owes = gilWageOn() && bot.wagePrice > 0 && !bot.wageAfford;
    if (wageAttemptReset(owes, room >= kBagRoom))
    {
        bot.wageReadyUntil = {};
        bot.wageAttemptAt  = {};
    }
    if (room >= kBagRoom)
    {
        // A wage that found nothing to sell is waiting this out. Clearing it here would look again every tick.
        if (!(gilWageOn() && tick < bot.shopSellAfter))
        {
            bot.shopNoSell    = false;
            bot.shopSellAfter = {};
            bot.shopSellScan  = {};
        }
        return false;
    }
    // The same stacks price higher on a bazaar. Leave them for that sit; do not walk them to an NPC.
    // After the sit, still do not vendor them. Vendoring is only the fallback when Jeuno is not loaded yet.
    // SELL_LOOT: only while the claim lasts.
    const bool claimOver = sellLootOn() && (bot.bazaarSat || tick >= bot.bazaarClaimUntil);
    if (!claimOver && bazaarOn() && bot.bazaarOffer && bot.bazaarRicher && (bot.bazaarSat || bazaarCanReach(bot, PChar)))
    {
        return false;
    }
    if (bot.shopNoSell || PChar->PAI == nullptr || PChar->PAI->IsEngaged() || PChar->isDead())
    {
        return false;
    }

    // One sellable stack among crystals and seals is not a trip. A full bag still goes, for any slot it frees.
    // A later tick that becomes worth it does not wait out the rest of the backoff.
    // Inside the backoff an unchanged fingerprint repeats the last "not worth it" (nothing to log, nothing
    // to set) without the keepItem pass. Invalidated by any fingerprint change, kSellRescan, the end of the
    // backoff, a "worth it" scan, and a bag with room (both clear shopSellScan).
    const bool backoff = tick < bot.shopSellAfter;
    const auto print   = backoff ? sellFingerprint(bot, PChar, room) : uint64{ 0 };
    if (backoff && bot.shopSellScan != timer::time_point{} && tick < bot.shopSellScan + kSellRescan && print == bot.shopSellSeen)
    {
        return false;
    }
    // The wage hold is its own clock. Do not scan the bag, and do not fall through to an ordinary
    // sell. The fingerprint shortcut above still covers an unchanged "not worth it" bag.
    if (wageHoldBlocksSell(tick < bot.wageSellHoldUntil, false))
    {
        return false;
    }
    const auto freeing = sellableSlots(bot, PChar);
    if (freeing < 0)
    {
        return false;
    }
    // SELL_LOOT: under five free slots one stack is worth it, or the bag stays just too full to farm with.
    const bool worth = freeing >= kSellSlots || ((room == 0 || sellLootOn()) && freeing >= 1);
    if (!worth)
    {
        if (!backoff)
        {
            ShowInfoFmt("bots: {} skips shopping: selling would free {} slot{}", bot.name, freeing, freeing == 1 ? "" : "s");
            bot.shopSellAfter = tick + kSellWait;
        }
        bot.shopSellSeen = backoff ? print : sellFingerprint(bot, PChar, room);
        bot.shopSellScan = tick;
        return false;
    }
    // The ordinary backoff ends. wageSellHoldUntil is a different clock; a scan does not clear it.
    bot.shopSellAfter = {};
    bot.shopSellScan  = {};

    // The field spot, or a starter trip that has not left, is what bounces a sell back into the zone
    // loop. An idle bot under SOLO_BELOW, or one whose activity already stopped, can still leave to sell.
    const bool fieldSpot = bot.activitySpot.has_value() &&
                           (bot.activity == Activity::Solo || bot.activity == Activity::Seeking || bot.activity == Activity::Farm ||
                            bot.activity == Activity::Gather);
    const bool holdCrossSell = fieldSpot || bot.toStarter;
    // A cancelled cross-zone sell waits three minutes while the field spot is still set.
    if (tick < bot.shopCrossAfter && holdCrossSell)
    {
        return false;
    }
    // The full-bag path cancels a cross-zone walk and arms the backoff. Leave the bag for the wage
    // only while a sell can start. One ready answer lasts one window. If that window ends with no
    // trip, the ordinary sell runs for one more window. After that the attempt is stale: a sell
    // that can start opens a new window instead of cancelling the cross-zone walk on the first tick.
    if (owes)
    {
        WageGateFacts gate;
        gate.reuse       = tick < bot.wageReadyUntil;
        gate.attempted   = bot.wageAttemptAt != timer::time_point{};
        gate.elapsed     = gate.attempted && tick >= bot.wageAttemptAt + std::chrono::seconds(kWageSlot);
        gate.fallExpired = gate.attempted && tick >= bot.wageAttemptAt + std::chrono::seconds(kWageSlot * 2);
        if (wageGateNeedsReady(gate))
        {
            gate.ready = wageSellReady(bot, PChar, tick, true);
        }
        switch (wageSellGate(gate))
        {
            case WageSellGate::Skip:
                if (!gate.reuse || gate.fallExpired)
                {
                    bot.wageReadyUntil = tick + std::chrono::seconds(kWageSlot);
                    if (!gate.attempted || gate.fallExpired)
                    {
                        bot.wageAttemptAt = tick;
                    }
                }
                return false;
            case WageSellGate::FallThrough:
                break;
            case WageSellGate::Ignore:
                bot.wageReadyUntil = {};
                bot.wageAttemptAt  = {};
                break;
        }
    }

    int  best  = -1;
    int  score = 0;
    for (uint16 vendor = 0; vendor < std::size(shops::kVendors); ++vendor)
    {
        const auto& row = shops::kVendors[vendor];
        if (pastShop(row.zone) || vendorUnreached(PChar, row) || menuVendor(row) || row.guild != 0 || row.count == 0)
        {
            continue;
        }
        const auto sc = vendorScore(PChar, row);
        if (best < 0 || sc < score)
        {
            best  = vendor;
            score = sc;
        }
    }
    if (best < 0)
    {
        ShowInfoFmt("bots: {} skips shopping: no vendor", bot.name);
        bot.shopNoSell = true;
        return false;
    }
    // A free-time walk that found no path waits three minutes only when this vendor is in another zone.
    if (moveFreeOn() && tick < bot.shopCrossAfter &&
        static_cast<uint16>(PChar->getZone()) != shops::kVendors[static_cast<uint16>(best)].zone)
    {
        return false;
    }
    // SELL_LOOT: a walk to another zone has to pay. The bag is looked at again when it changes, as after "not worth it".
    if (sellLootOn() && static_cast<uint16>(PChar->getZone()) != shops::kVendors[static_cast<uint16>(best)].zone &&
        !sellloot::farWorth(surplusValue(bot, PChar)))
    {
        bot.shopSellAfter = tick + kSellWait;
        bot.shopSellSeen  = sellFingerprint(bot, PChar, room);
        bot.shopSellScan  = tick;
        return false;
    }
    beginTrip(bot, PChar, static_cast<uint16>(best), true, tick);
    if (!bot.shop)
    {
        // S415 R33 (5): a leader's trip refused (leadHoldsShop). Back off as a "not worth it" scan does, so the bag scan and
        // the vendor loop do not run again every tick; a changed bag (fingerprint) or the rescan looks again.
        bot.shopSellAfter = tick + kSellWait;
        bot.shopSellSeen  = sellFingerprint(bot, PChar, room);
        bot.shopSellScan  = tick;
        return false;
    }
    if (holdCrossSell && bot.shop->zone != PChar->getZone())
    {
        releaseShop(bot);
        bot.shopCrossAfter = tick + std::chrono::minutes(3);
        return false;
    }
    return true;
}

auto shopHoldsLoot(const Bot& bot, CCharEntity* PChar) -> bool
{
    // A wage stack is kept when a wage sell can start now, or a wage trip is already walking.
    // The five second fingerprint rescan is not part of this: restock would delete the pile.
    // A pile the wage cannot take falls through to the old hold.
    if (gilWageOn() && shoppingOn() && PChar != nullptr && PChar->loc.zone != nullptr && !bot.citizen)
    {
        const auto room = freeRoom(PChar);
        WageHoldFacts hold;
        hold.wageOn     = true;
        hold.shopping   = true;
        hold.wageTrip   = bot.shop && bot.shop->wage;
        hold.nearlyFull = room >= 0 && room < kBagRoom;
        hold.bagBlocked = bot.shopNoSell || bot.fishing || bot.crafting || bot.gather || auctionBusy(bot);
        if (!bot.shop && hold.nearlyFull && !hold.bagBlocked)
        {
            hold.canStart = wageSellReady(bot, PChar, timer::now(), false);
        }
        if (wageHoldsPurge(hold))
        {
            return true;
        }
    }
    if (!shoppingOn() || PChar == nullptr || PChar->loc.zone == nullptr || bot.citizen || PChar->PParty != nullptr)
    {
        return false;
    }
    if (bot.shop)
    {
        return true;
    }
    if (bot.shopNoSell || bot.fishing || bot.crafting || bot.gather || auctionBusy(bot))
    {
        return false;
    }
    const auto room = freeRoom(PChar);
    if (room < 0 || room >= kBagRoom)
    {
        return false;
    }
    // The house is holding the bag, so the purge may delete what an NPC would not buy. Off, this is the old "bag is full" hold.
    if (settingOr<bool>("bots.AH_ENABLED", false))
    {
        auto* PBag = PChar->getStorage(xi::Container::Inventory);
        if (PBag == nullptr)
        {
            return false;
        }
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            const auto* PItem = PBag->GetItem(slot);
            if (PItem != nullptr && !keepItem(bot, PChar, PItem))
            {
                return true;
            }
        }
        return false;
    }
    // SELL_LOOT: with nothing for sale there is nothing to wait for, and the purge makes the room.
    return !sellLootOn() || sellableSlots(bot, PChar) > 0;
}

namespace
{

constexpr uint16 kPortJeuno    = 246;
constexpr uint16 kUpperJeuno   = 244;
constexpr uint16 kLowerJeuno   = 245;
constexpr float  kNpcClear     = 8.0f;
constexpr float  kLineClear    = 12.0f;
constexpr float  kSellerGap    = 2.5f;
constexpr float  kStandNear    = 1.5f;
constexpr uint32 kPriceCap     = 99999999;
constexpr uint16 kSickle       = 1020;
constexpr uint16 kHatchet      = 1021;
constexpr uint16 kPickaxe      = 605;
constexpr uint16 kAutomatonOil = 18731;
constexpr uint8  kPhaseComment = 1;
constexpr uint8  kPhaseMenu    = 2;
constexpr uint8  kPhasePrice   = 3;
constexpr uint8  kPhasePublish = 4;
constexpr uint8  kPhaseSit     = 5;

struct RowSpot
{
    float x;
    float y;
    float z;
};

// Port Jeuno, stepped away from Gekko. Upper Jeuno is shifted off the Lower Jeuno zoneline at (4.76, -1.80, -54.88).
constexpr RowSpot kPortRow[] = {
    { -80.00f, 8.0f, -20.00f }, { -82.01f, 8.0f, -22.22f }, { -84.03f, 8.0f, -24.45f },
    { -86.04f, 8.0f, -26.67f }, { -88.05f, 8.0f, -28.90f }, { -90.06f, 8.0f, -31.12f },
};

constexpr RowSpot kUpperRow[] = {
    { 18.0f, -3.0f, -62.0f }, { 21.0f, -3.0f, -62.0f }, { 24.0f, -3.0f, -62.0f },
    { 27.0f, -3.0f, -62.0f }, { 30.0f, -3.0f, -62.0f }, { 33.0f, -3.0f, -62.0f },
};

// Lower Jeuno, southwest of the auction counters. About 3 yalms between spots. Farm parties only.
constexpr RowSpot kLowerRow[] = {
    { -21.00f, 0.0f, -43.00f }, { -22.42f, 0.0f, -45.64f }, { -23.84f, 0.0f, -48.28f },
    { -25.26f, 0.0f, -50.92f }, { -26.68f, 0.0f, -53.56f }, { -28.10f, 0.0f, -56.20f },
};

struct LineAt
{
    float x;
    float y;
    float z;
};

constexpr LineAt kPortLines[] = {
    { 54.979f, -3.629f, -0.019f }, { -150.994f, -6.324f, -22.820f }, { -157.114f, 9.878f, 100.055f }, { -197.560f, -8.546f, 0.005f },
};

constexpr LineAt kUpperLines[] = {
    { -106.095f, -4.637f, 189.999f }, { 4.763f, -1.796f, -54.883f }, { 46.000f, -6.542f, -30.915f }, { 49.180f, -9.642f, -82.946f },
};

constexpr LineAt kLowerLines[] = {
    { -123.065f, -4.435f, -200.691f }, { 0.177f, -6.280f, 59.589f }, { 29.694f, -3.019f, 41.444f }, { 43.944f, -9.359f, 88.580f },
};

struct SpotHold
{
    uint32     charId{};
    xi::ZoneId zone{};
    uint8      index{};
};

std::vector<SpotHold>                    gHolds;
std::set<uint32>                         gPriced;
std::map<uint32, Place>                  gLeave;
std::map<uint32, std::string>            gLeaveWhy;
std::map<uint32, std::map<uint16, uint32>> gOthers;

auto rowPos(const RowSpot& row) -> position_t
{
    position_t pos{};
    pos.x = row.x;
    pos.y = row.y;
    pos.z = row.z;
    return pos;
}

auto bazaarZoneId(const Bot& bot) -> xi::ZoneId
{
    if (bot.bazaarKind == 1)
    {
        return static_cast<xi::ZoneId>(kPortJeuno);
    }
    if (bot.bazaarKind == 4)
    {
        return static_cast<xi::ZoneId>(kLowerJeuno);
    }
    return static_cast<xi::ZoneId>(kUpperJeuno);
}

// NPC_REACH_FIX: the row this zone uses, put on the mesh the first time the zone is asked for on this map. A spot with no
// ground under it is left out, with one line. A zone with no mesh keeps its points.
struct GroundSpot
{
    position_t pos{};
    bool       ok{};
};

auto groundRow(const xi::ZoneId zone) -> const std::array<GroundSpot, 6>&
{
    static std::map<uint16, std::array<GroundSpot, 6>> rows;
    static const std::array<GroundSpot, 6>             none{};
    const auto                                         id = static_cast<uint16>(zone);
    if (const auto it = rows.find(id); it != rows.end())
    {
        return it->second;
    }
    auto* PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        return none;
    }
    auto&       out  = rows[id];
    auto*       mesh = PZone->navMesh();
    const auto& from = npcreach::bazaarRow(id);
    for (std::size_t i = 0; i < from.size(); ++i)
    {
        const auto& row = from[i];
        out[i].pos      = position_t{ row.x, row.y, row.z, 0, row.rot };
        if (mesh == nullptr)
        {
            out[i].ok = true;
            continue;
        }
        const auto near = navClosest(mesh, out[i].pos, true);
        out[i].ok       = near.point && distance(*near.point, out[i].pos, true) <= npcreach::kGroundFlat &&
                    std::fabs(near.point->y - out[i].pos.y) <= npcreach::kGroundDrop;
        if (out[i].ok)
        {
            // The mesh's x and z. The height stays the floor's own: the mesh runs a little above it.
            out[i].pos.x = near.point->x;
            out[i].pos.z = near.point->z;
        }
        else
        {
            ShowInfoFmt("bots: bazaar spot {} in {} skipped: no ground at {:.1f},{:.1f},{:.1f}", i, zoneLabel(zone), row.x, row.y, row.z);
        }
    }
    return out;
}

auto spotCount(const xi::ZoneId zone) -> uint8
{
    const auto id = static_cast<uint16>(zone);
    if (npcReachFixOn())
    {
        return static_cast<uint8>(npcreach::bazaarRow(id).size());
    }
    if (id == kPortJeuno)
    {
        return static_cast<uint8>(std::size(kPortRow));
    }
    if (id == kLowerJeuno)
    {
        return static_cast<uint8>(std::size(kLowerRow));
    }
    return static_cast<uint8>(std::size(kUpperRow));
}

auto spotPos(const xi::ZoneId zone, const uint8 index) -> position_t
{
    const auto id = static_cast<uint16>(zone);
    if (npcReachFixOn())
    {
        return groundRow(zone)[index].pos;
    }
    if (id == kPortJeuno)
    {
        return rowPos(kPortRow[index]);
    }
    if (id == kLowerJeuno)
    {
        return rowPos(kLowerRow[index]);
    }
    return rowPos(kUpperRow[index]);
}

auto listsItem(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (PItem == nullptr || PChar == nullptr || PItem->isType(ITEM_CURRENCY) || PItem->hasFlag(xi::ItemFlag::Exclusive))
    {
        return false;
    }
    // A farm bazaar cannot list Rare. Ordinary bazaars still can, on this server.
    if (bot.egFarm && PItem->hasFlag(xi::ItemFlag::Rare))
    {
        return false;
    }
    // Same decision as NPC sell: the house wins when it can price the stack and the caps have room.
    // Farm goods stay with the bazaar. The house must not take the claws and shells.
    if (!bot.egFarm && auctionProtects(bot, PChar, PItem))
    {
        return false;
    }
    if (PItem->isType(ITEM_EQUIPMENT) || PItem->isType(ITEM_WEAPON) || PItem->isType(ITEM_LINKSHELL))
    {
        return false;
    }
    if (keptScroll(PChar, PItem))
    {
        return false;
    }
    const auto id = PItem->getID();
    if (foodKept(PChar, PItem))
    {
        return false;
    }
    if (id == kEchoDrops || id == kSilentOil || id == kPrismPowder || id == kAutomatonOil || id == static_cast<uint16>(ITEMID::SHIHEI))
    {
        return false;
    }
    if ((bot.ammoId != 0 && id == bot.ammoId) || knownFishingRod(id) || knownFishingBait(id) || id == kSickle || id == kHatchet || id == kPickaxe)
    {
        return false;
    }
    // A farm sit lists the shells and claws. Those are craft materials, so that exclusion is for ordinary bazaars.
    if (!bot.egFarm && (ownsCraftMaterial(bot, id) || id == bot.wantedItem || id == bot.farmItem))
    {
        return false;
    }
    if (PItem->isBusy() && PItem->getCharPrice() == 0)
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
    return true;
}

auto skipOffer(const char* reason) -> bool
{
    const auto why = std::string_view(reason != nullptr ? reason : "");
    return why == "party invite" || why == "joined a party" || why == "idle" || why == "bazaar" || why == "zoning";
}

// A bazaar price is per unit, so a stack sale counts as its per-unit price.
auto unitSale(const uint16 itemId, const uint32 sale, const bool stack) -> uint32
{
    if (!stack)
    {
        return sale;
    }
    const auto*  PItem = xi::items::lookup(itemId);
    const uint32 units = PItem != nullptr ? std::max<uint32>(PItem->getStackSize(), 1) : 1;
    return std::max<uint32>(sale / units, 1);
}

auto saleMedian(std::vector<uint32>& sales) -> std::optional<uint32>
{
    if (sales.empty())
    {
        return std::nullopt;
    }
    std::ranges::sort(sales);
    const auto n = sales.size();
    if (n % 2 == 1)
    {
        return sales[n / 2];
    }
    return static_cast<uint32>((static_cast<uint64>(sales[n / 2 - 1]) + sales[n / 2]) / 2);
}

auto medianSale(const uint16 itemId) -> std::optional<uint32>
{
    const auto          rows = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT sale, stack FROM auction_house WHERE itemid = ? AND sale > 0 ORDER BY sell_date DESC LIMIT 10", itemId);
    }());
    std::vector<uint32> sales;
    FOR_DB_MULTIPLE_RESULTS(rows)
    {
        sales.push_back(unitSale(itemId, rows->get<uint32>("sale"), rows->get<uint8>("stack") != 0));
    }
    return saleMedian(sales);
}

// medianSale for many items in one round trip per kMedianBatch ids: the same last 10 sales per item
// (ROW_NUMBER over sell_date DESC stands in for the per-item LIMIT 10). Unused placeholders bind
// item 0, which has no sales. An item with no sales, or a failed query, has no entry, as medianSale
// would return nullopt. Nothing is cached: every call reads the table as it is now.
constexpr std::size_t kMedianBatch = 16;

auto medianSales(const std::vector<uint16>& ids) -> std::map<uint16, uint32>
{
    std::map<uint16, uint32> out;
    for (std::size_t at = 0; at < ids.size(); at += kMedianBatch)
    {
        std::array<uint16, kMedianBatch> q{};
        std::copy_n(ids.begin() + static_cast<std::ptrdiff_t>(at), std::min(kMedianBatch, ids.size() - at), q.begin());
        const auto rows = ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("SELECT itemid, sale, stack FROM (SELECT itemid, sale, stack, "
                                    "ROW_NUMBER() OVER (PARTITION BY itemid ORDER BY sell_date DESC) AS n "
                                    "FROM auction_house WHERE itemid IN (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) AND sale > 0) AS t "
                                    "WHERE n <= 10",
                                    q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], q[8], q[9], q[10], q[11], q[12], q[13], q[14], q[15]);
        }());
        if (!rows)
        {
            // Needs window functions (MariaDB 10.2+). A failure would quietly turn every quote into the markup.
            thread_local bool warned = false;
            if (!warned)
            {
                warned = true;
                ShowWarningFmt("bots: bazaar median query failed; quotes fall back to the markup");
            }
            continue;
        }
        std::map<uint16, std::vector<uint32>> sales;
        FOR_DB_MULTIPLE_RESULTS(rows)
        {
            const auto id = rows->get<uint16>("itemid");
            sales[id].push_back(unitSale(id, rows->get<uint32>("sale"), rows->get<uint8>("stack") != 0));
        }
        for (auto& [id, list] : sales)
        {
            if (const auto med = saleMedian(list))
            {
                out[id] = *med;
            }
        }
    }
    return out;
}

// Floor, then the cached history or the markup. The same-zone undercut is applied later, once, at the sit.
auto quoteFrom(const std::optional<uint32> med, const uint32 floor) -> uint32
{
    uint32 price = 0;
    if (med)
    {
        price = *med;
    }
    else if (floor > 0)
    {
        const auto raw = static_cast<uint64>(floor) * settingOr<uint32>("bots.BAZAAR_MARKUP", 4);
        price          = static_cast<uint32>(std::min<uint64>(raw, kPriceCap));
    }
    if (price == 0)
    {
        return 0;
    }
    if (floor > 0 && price < floor)
    {
        price = floor;
    }
    if (floor > 0)
    {
        const auto cap = std::min<uint64>(static_cast<uint64>(floor) * 40ull, kPriceCap);
        if (price > cap)
        {
            price = static_cast<uint32>(cap);
        }
    }
    return std::min(price, kPriceCap);
}

auto quoteOf(const uint16 itemId, const uint32 floor) -> uint32
{
    return quoteFrom(medianSale(itemId), floor);
}

void fillQuotes(Bot& bot, CCharEntity* PChar)
{
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return;
    }
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        auto* PItem = PBag->GetItem(slot);
        if (!listsItem(bot, PChar, PItem) || bot.bazaarQuote.contains(PItem->getID()))
        {
            continue;
        }
        bot.bazaarQuote[PItem->getID()] = quoteOf(PItem->getID(), PItem->getBasePrice());
    }
}

auto pricedQuote(const Bot& bot) -> bool
{
    return std::ranges::any_of(bot.bazaarQuote, [](const auto& row) { return row.second > 0; });
}

void scanOthers(const Bot& bot, CCharEntity* PChar)
{
    auto& book = gOthers[bot.charId];
    book.clear();
    if (PChar->loc.zone == nullptr)
    {
        return;
    }
    PChar->loc.zone->ForEachChar(
        [&](CCharEntity* POther)
        {
            if (POther == nullptr || POther->id == PChar->id)
            {
                return;
            }
            auto* PBag = POther->getStorage(xi::Container::Inventory);
            if (PBag == nullptr)
            {
                return;
            }
            for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
            {
                const auto* PItem = PBag->GetItem(slot);
                if (PItem == nullptr || PItem->getCharPrice() == 0)
                {
                    continue;
                }
                const auto price = PItem->getCharPrice();
                const auto floor = PItem->getBasePrice();
                if (floor > 0 && price <= floor)
                {
                    continue;
                }
                auto& best = book[PItem->getID()];
                if (best == 0 || price < best)
                {
                    best = price;
                }
            }
        });
}

auto finalPrice(const Bot& bot, const uint16 itemId, const uint32 floor) -> uint32
{
    const auto it = bot.bazaarQuote.find(itemId);
    auto       price = it != bot.bazaarQuote.end() ? it->second : 0u;
    if (price == 0)
    {
        return 0;
    }
    if (const auto book = gOthers.find(bot.charId); book != gOthers.end())
    {
        if (const auto other = book->second.find(itemId); other != book->second.end() && other->second > floor)
        {
            const auto under = other->second - 1;
            price            = under < floor ? floor : under;
        }
    }
    if (floor > 0)
    {
        const auto cap = std::min<uint64>(static_cast<uint64>(floor) * 40ull, kPriceCap);
        if (price > cap)
        {
            price = static_cast<uint32>(cap);
        }
        if (price < floor)
        {
            price = floor;
        }
    }
    return std::min(price, kPriceCap);
}

void dropStaleHolds()
{
    std::erase_if(gHolds, [](const SpotHold& hold) { return zoneutils::GetChar(hold.charId) == nullptr; });
}

auto holdTaken(const xi::ZoneId zone, const uint8 index, const uint32 self) -> bool
{
    dropStaleHolds();
    return std::ranges::any_of(gHolds, [&](const SpotHold& hold) { return hold.charId != self && hold.zone == zone && hold.index == index; });
}

void takeHold(const uint32 charId, const xi::ZoneId zone, const uint8 index)
{
    std::erase_if(gHolds, [&](const SpotHold& hold) { return hold.charId == charId; });
    gHolds.push_back(SpotHold{ charId, zone, index });
}

auto nearPoint(const position_t& pos, const float x, const float y, const float z, const float within) -> bool
{
    position_t at{};
    at.x = x;
    at.y = y;
    at.z = z;
    return distance(pos, at) < within;
}

auto nearLine(const xi::ZoneId zone, const position_t& pos) -> bool
{
    const auto hit = [&](const LineAt& line) { return nearPoint(pos, line.x, line.y, line.z, kLineClear); };
    const auto id = static_cast<uint16>(zone);
    if (id == kPortJeuno)
    {
        return std::ranges::any_of(kPortLines, hit);
    }
    if (id == kLowerJeuno)
    {
        return std::ranges::any_of(kLowerLines, hit);
    }
    return std::ranges::any_of(kUpperLines, hit);
}

auto nearNpc(CZone* PZone, const position_t& pos) -> bool
{
    bool hit = false;
    PZone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (!hit && PNpc != nullptr && distance(PNpc->loc.p, pos) < kNpcClear)
            {
                hit = true;
            }
        });
    return hit;
}

auto nearSeller(CZone* PZone, const position_t& pos, const uint32 self) -> bool
{
    bool hit = false;
    PZone->ForEachChar(
        [&](CCharEntity* POther)
        {
            if (!hit && POther != nullptr && POther->id != self && distance(POther->loc.p, pos) < kSellerGap)
            {
                hit = true;
            }
        });
    return hit;
}

// BAZAAR_STUCK_FIX: spots a bazaar walk gave up on, and the per-bot cooldown. Bounded (bot_bazaar_stuck.h).
auto stuckBook() -> bazaarstuck::Book&
{
    static bazaarstuck::Book book;
    return book;
}

auto stuckFixOn() -> bool
{
    return settingOr<bool>("bots.BAZAAR_STUCK_FIX", false);
}

auto spotOk(CCharEntity* PChar, const xi::ZoneId zone, const uint8 index) -> bool
{
    if (holdTaken(zone, index, PChar->id))
    {
        return false;
    }
    if (stuckFixOn() && bazaarstuck::spotBanned(stuckBook(), PChar->id, static_cast<uint16>(zone), index, timer::now()))
    {
        return false;
    }
    auto* PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        return true;
    }
    if (npcReachFixOn() && !groundRow(zone)[index].ok)
    {
        return false;
    }
    const auto pos = spotPos(zone, index);
    if (nearLine(zone, pos) || nearNpc(PZone, pos) || nearSeller(PZone, pos, PChar->id))
    {
        return false;
    }
    // A doorway or the front of an NPC. The 12-yalm line check and the 2.5-yalm seller gap above
    // already cover "3 yalms from a zone line" and "2 yalms apart".
    bool bad = false;
    PZone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (bad || PNpc == nullptr || PNpc->status != xi::Status::Normal)
            {
                return;
            }
            const float dy = PNpc->loc.p.y - pos.y;
            if (dy > 3.0f || dy < -3.0f || distance(PNpc->loc.p, pos, true) >= 3.0f)
            {
                return;
            }
            const auto name = lowerCase(prettyName(PNpc->getName()));
            if (saysPhrase(name, { "door", "gate" }) || facing(PNpc->loc.p, pos, 64))
            {
                bad = true;
            }
        });
    return !bad;
}

auto pickSpot(CCharEntity* PChar, const xi::ZoneId zone, const uint8 tried) -> std::optional<uint8>
{
    for (uint8 index = 0; index < spotCount(zone); ++index)
    {
        if ((tried & static_cast<uint8>(1u << index)) != 0)
        {
            continue;
        }
        if (spotOk(PChar, zone, index))
        {
            return index;
        }
    }
    return std::nullopt;
}

void sendComment(Bot& bot, PacketSystem& packets)
{
    auto  packet = makePacket<GP_CLI_COMMAND_INSPECT_MESSAGE>();
    auto* msg    = packet->as<GP_CLI_COMMAND_INSPECT_MESSAGE>();
    std::memset(msg->sInspectMessage, 0, sizeof(msg->sInspectMessage));
    const auto text = settingOr<std::string>("bots.BAZAAR_MESSAGE", std::string("Selling."));
    const auto n    = std::min<std::size_t>(text.size(), 120);
    if (n > 0)
    {
        std::memcpy(msg->sInspectMessage, text.data(), n);
    }
    send(bot, packets, *packet);
}

void sendMenu(Bot& bot, PacketSystem& packets)
{
    auto packet                                          = makePacket<GP_CLI_COMMAND_BAZAAR_CLOSE>();
    packet->as<GP_CLI_COMMAND_BAZAAR_CLOSE>()->AllListClearFlg = 0;
    send(bot, packets, *packet);
}

void sendSlotPrice(Bot& bot, PacketSystem& packets, const uint8 slot, const uint32 price)
{
    auto  packet     = makePacket<GP_CLI_COMMAND_BAZAAR_ITEMSET>();
    auto* set        = packet->as<GP_CLI_COMMAND_BAZAAR_ITEMSET>();
    set->ItemIndex = slot;
    set->Price     = price;
    send(bot, packets, *packet);
}

void sendPublish(Bot& bot, PacketSystem& packets)
{
    auto packet = makePacket<GP_CLI_COMMAND_BAZAAR_OPEN>();
    send(bot, packets, *packet);
}

auto sitLength() -> timer::duration
{
    const auto minutes = settingOr<uint32>("bots.BAZAAR_SIT_MINUTES", 120);
    return std::chrono::minutes(minutes == 0 ? 120 : minutes);
}

auto holdsItem(CCharEntity* PChar, const uint16 itemId) -> bool
{
    auto* PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (PBag == nullptr)
    {
        return false;
    }
    for (uint8 slot = 0; slot <= PBag->GetSize(); ++slot)
    {
        if (const auto* PItem = PBag->GetItem(slot); PItem != nullptr && PItem->getID() == itemId)
        {
            return true;
        }
    }
    return false;
}

auto buyerName(CCharEntity* PSeller, const uint16 itemId) -> std::string
{
    std::vector<CCharEntity*> customers;
    for (const auto& id : PSeller->BazaarCustomers)
    {
        if (auto* PWho = id.resolve<CCharEntity>(); PWho != nullptr && PWho->id != PSeller->id)
        {
            customers.push_back(PWho);
        }
    }
    if (customers.size() == 1)
    {
        return customers.front()->getName();
    }
    const auto named = [&](const std::vector<CCharEntity*>& group) -> std::string
    {
        std::string found;
        int         holds = 0;
        for (auto* PWho : group)
        {
            if (PWho != nullptr && holdsItem(PWho, itemId))
            {
                found = PWho->getName();
                ++holds;
            }
        }
        return holds == 1 ? found : std::string();
    };
    if (const auto one = named(customers); !one.empty())
    {
        return one;
    }
    if (customers.empty() && PSeller->loc.zone != nullptr)
    {
        std::vector<CCharEntity*> players;
        PSeller->loc.zone->ForEachChar(
            [&](CCharEntity* PWho)
            {
                if (PWho != nullptr && PWho->id != PSeller->id && !isPoolChar(PWho->id))
                {
                    players.push_back(PWho);
                }
            });
        if (const auto one = named(players); !one.empty())
        {
            return one;
        }
    }
    return "a buyer";
}

void watchSales(Bot& bot, CCharEntity* PChar)
{
    auto& trip = *bot.bazaar;
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return;
    }
    struct Change
    {
        uint16 item{};
        uint32 count{};
        uint32 price{};
    };
    std::vector<Change> changes;
    for (auto it = trip.watched.begin(); it != trip.watched.end();)
    {
        const auto& was  = it->second;
        const auto* now  = PBag->GetItem(it->first);
        const auto  same = now != nullptr && now->getID() == was.item;
        const auto  left = same ? now->getQuantity() : 0;
        if (left < was.qty)
        {
            changes.push_back(Change{ was.item, was.qty - left, was.price });
            if (left == 0)
            {
                it = trip.watched.erase(it);
                continue;
            }
            it->second.qty = left;
        }
        ++it;
    }
    const auto gil    = gilOf(PChar);
    const auto gained = gil > trip.gil ? gil - trip.gil : 0;
    uint32     expect = 0;
    for (const auto& change : changes)
    {
        expect += change.price * change.count;
    }
    for (const auto& change : changes)
    {
        auto paid = change.price * change.count;
        if (changes.size() == 1 && gained > 0)
        {
            paid = gained;
        }
        else if (expect > 0 && gained > 0)
        {
            paid = static_cast<uint32>(static_cast<uint64>(gained) * paid / expect);
        }
        ShowInfoFmt("bots: {} sells {} {} by bazaar to {} for {}g", bot.name, change.count, itemLabel(change.item), buyerName(PChar, change.item), paid);
    }
    trip.gil = gil;
}

void armWatch(Bot& bot, CCharEntity* PChar)
{
    auto& trip = *bot.bazaar;
    trip.watched.clear();
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return;
    }
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (PItem == nullptr || PItem->getCharPrice() == 0)
        {
            continue;
        }
        trip.watched[slot] = BazaarTrip::Stack{ PItem->getID(), PItem->getQuantity(), PItem->getCharPrice() };
    }
    trip.gil = gilOf(PChar);
}

auto endSit(Bot& bot, PacketSystem& packets, const char* reason) -> bool
{
    endFreeRoute(bot.charId, "bazaar");
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
    }
    bot.tripReason = reason;
    return false;
}

} // namespace

auto bazaarOn() -> bool
{
    return settingOr<bool>("bots.BAZAAR", false);
}

auto bazaarStuckFixOn() -> bool
{
    return stuckFixOn();
}

void noteBazaarStuck(const Bot& bot, const bool offMesh, const timer::time_point tick)
{
    if (!stuckFixOn() || !bot.bazaar || !bot.activitySpot || bot.townBazaar)
    {
        return;
    }
    // Only the walk to the spot itself bans it. A give-up at a line, a door or in another zone is not this spot's fault.
    auto*      PChar   = bot.entity();
    const bool atSpot  = PChar != nullptr && PChar->getZone() == bot.activitySpot->zone && walkBlocked(bot.charId, bot.activitySpot->pos);
    const auto zone    = static_cast<uint16>(bot.activitySpot->zone);
    const auto index   = bot.bazaar->spot;
    const auto verdict = bazaarstuck::noteStuck(stuckBook(), bot.charId, zone, index, atSpot, atSpot && offMesh, tick);
    if (verdict.banned)
    {
        ShowInfoFmt("bots: {} bans bazaar spot {} in {} for 30 min ({}){}", bot.name, index, zoneLabel(bot.activitySpot->zone),
                    verdict.serverWide ? "off mesh, every bot" : "this bot", verdict.cooldown ? "; bazaar cools down 10 min" : "");
    }
    else if (verdict.cooldown)
    {
        ShowInfoFmt("bots: {} bazaar cools down 10 min (stuck on the way to {})", bot.name, zoneLabel(bot.activitySpot->zone));
    }
}

void forgetBazaarStuck(const uint32 charId)
{
    bazaarstuck::forget(stuckBook(), charId);
}

void bazaarStuckCensus(const timer::time_point tick)
{
    static timer::time_point next{};
    if (!stuckFixOn())
    {
        return;
    }
    if (next == timer::time_point{})
    {
        next = tick + std::chrono::hours(1);
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + std::chrono::hours(1);
    auto& book = stuckBook();
    ShowInfoFmt("{}", bazaarstuck::censusLine(book.count));
    book.count = {};
}

auto townHasSellable(Bot& bot, CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    fillQuotes(bot, PChar);
    return pricedQuote(bot);
}

void townBazaarBegin(Bot& bot, CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    bot.townBazaar = true;
    BazaarTrip trip;
    trip.fixed = true;
    // The mood ends the sit. This only stops the walk phase's "too long" from firing on an unset clock.
    bot.bazaar        = std::move(trip);
    bot.activitySpot  = Place{ PChar->getZone(), PChar->loc.p };
    bot.activityUntil = timer::now() + std::chrono::minutes(90);
}

auto bazaarCanReach(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (!bazaarOn() || PChar == nullptr || bot.bazaarKind == 0)
    {
        return false;
    }
    const auto zone = bazaarZoneId(bot);
    return zoneutils::GetZone(zone) != nullptr && pickSpot(PChar, zone, 0).has_value();
}

void noteBazaarStock(Bot& bot, const Activity which, const char* reason)
{
    if (!bazaarOn() || skipOffer(reason))
    {
        return;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr)
    {
        return;
    }
    bot.bazaarKind = which == Activity::Fish ? 1 : which == Activity::Gather ? 3 : 2;
    bot.bazaarQuote.clear();
    bot.bazaarOffer  = false;
    bot.bazaarRicher = false;
    auto* PBag       = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return;
    }
    // Listable stacks first, so their sale history is read in one query rather than one per item.
    std::vector<const CItem*> listed;
    std::vector<uint16>       ids;
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (!listsItem(bot, PChar, PItem))
        {
            continue;
        }
        listed.push_back(PItem);
        if (std::ranges::find(ids, PItem->getID()) == ids.end())
        {
            ids.push_back(PItem->getID());
        }
    }
    const auto medians = ids.empty() ? std::map<uint16, uint32>{} : medianSales(ids);
    for (const auto* PItem : listed)
    {
        const auto id    = PItem->getID();
        const auto floor = PItem->getBasePrice();
        const auto known = bot.bazaarQuote.find(id);
        const auto med   = medians.find(id);
        const auto price = known != bot.bazaarQuote.end()
                               ? known->second
                               : quoteFrom(med != medians.end() ? std::optional<uint32>(med->second) : std::nullopt, floor);
        if (known == bot.bazaarQuote.end())
        {
            bot.bazaarQuote[id] = price;
        }
        if (price > 0)
        {
            bot.bazaarOffer = true;
        }
        if (price > floor)
        {
            bot.bazaarRicher = true;
        }
    }
    if (bot.bazaarOffer)
    {
        bot.bazaarSat  = false;
        bot.bazaarRest = {};
        bot.bazaarClaimUntil = timer::now() + std::chrono::milliseconds(sellloot::kClaimMs);
    }
}

auto bazaarProtects(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (PItem == nullptr)
    {
        return false;
    }
    // The inventory purge runs whether or not BAZAAR is on. Farm claws and shells have to survive until Jeuno.
    if (bot.egFarm)
    {
        if (PItem->getCharPrice() != 0)
        {
            return true;
        }
        return listsItem(bot, PChar, PItem);
    }
    // A town-life sit prices through the same packets. The purge must leave those stacks alone,
    // including during the walk, before a price is on them.
    if (bot.townBazaar && (PItem->getCharPrice() != 0 || listsItem(bot, PChar, PItem)))
    {
        return true;
    }
    if (!bazaarOn())
    {
        return false;
    }
    if (PItem->getCharPrice() != 0)
    {
        return true;
    }
    if (!bot.bazaarOffer && bot.activity != Activity::Bazaar)
    {
        return false;
    }
    return listsItem(bot, PChar, PItem);
}

auto bazaarPreferSell(const Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    tickprof::Span errand(tickprof::Part::Errand);
    if (!bazaarOn() || !bot.bazaarOffer || !bot.bazaarRicher || bot.bazaarSat || PChar == nullptr || tick < bot.bazaarRest)
    {
        return false;
    }
    if (stuckFixOn() && bazaarstuck::coolingDown(stuckBook(), bot.charId, tick))
    {
        return false;
    }
    const auto room = freeRoom(PChar);
    return room >= 0 && room < kBagRoom && bazaarCanReach(bot, PChar);
}

auto startBazaar(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    // A town-life sit shares bot.bazaar. townBazaarYield closes it before this is called.
    if (!bazaarOn() || PChar == nullptr || PChar->isDead() || bot.citizen || PChar->PParty != nullptr || !bot.bazaarOffer || tick < bot.bazaarRest ||
        bot.townBazaar)
    {
        return false;
    }
    if (stuckFixOn() && bazaarstuck::coolingDown(stuckBook(), bot.charId, tick))
    {
        return false;
    }
    if (meetErrandWaits(bot, "bazaar"))
    {
        return false;
    }
    if (!pricedQuote(bot))
    {
        fillQuotes(bot, PChar);
    }
    if (!pricedQuote(bot))
    {
        return false;
    }
    const auto zone = bazaarZoneId(bot);
    if (zoneutils::GetZone(zone) == nullptr)
    {
        return false;
    }
    const auto index = pickSpot(PChar, zone, 0);
    if (!index)
    {
        return false;
    }
    takeHold(bot.charId, zone, *index);
    BazaarTrip trip;
    trip.spot  = *index;
    bot.bazaar = std::move(trip);
    bot.activitySpot = Place{ zone, spotPos(zone, *index) };
    bot.tripReason.clear();
    const char* why = "gather";
    if (bot.bazaarKind == 1)
    {
        why = "fish";
    }
    else if (bot.bazaarKind == 2)
    {
        why = "craft";
    }
    bot.activity      = Activity::Bazaar;
    bot.activityUntil = tick + std::chrono::minutes(30);
    ShowInfoFmt("bots: {} takes up bazaar ({}) at {}", bot.name, why, zoneLabel(zone));
    return true;
}

auto beginFarmSit(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || PChar->isDead() || !bot.egFarm || bot.townBazaar)
    {
        return false;
    }
    // Kind 4 is the Lower Jeuno row. Activity stays None: think() drops any activity while the bot is in a party.
    bot.bazaarKind = 4;
    fillQuotes(bot, PChar);
    const auto zone = bazaarZoneId(bot);
    if (zoneutils::GetZone(zone) == nullptr)
    {
        return false;
    }
    const auto index = pickSpot(PChar, zone, 0);
    if (!index)
    {
        return false;
    }
    takeHold(bot.charId, zone, *index);
    BazaarTrip trip;
    trip.spot        = *index;
    bot.bazaar       = std::move(trip);
    bot.activitySpot = Place{ zone, spotPos(zone, *index) };
    bot.tripReason.clear();
    bot.egSit         = true;
    bot.activityUntil = tick + std::chrono::minutes(30);
    return true;
}

auto onBazaarSit(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if ((!bazaarOn() && !bot.egSit && !bot.townBazaar) || !bot.bazaar || PChar == nullptr)
    {
        return endSit(bot, packets, bazaarOn() || bot.egSit || bot.townBazaar ? "no spot" : "turned off");
    }
    // Same spot or another zone. Walking up to the mat used to take the tick.
    // A town-life or farm sit that has begun stays: those callers treat false as "the sit ended".
    if (meetErrandWaits(bot, "bazaar"))
    {
        const bool begunSit = (bot.townBazaar && bot.bazaar->fixed) || bot.egSit;
        if (bot.activity == Activity::Bazaar)
        {
            stopActivity(bot, tick, "meet");
            return false;
        }
        if (!begunSit)
        {
            endSit(bot, packets, "meet");
            bot.bazaar.reset();
            return false;
        }
        return true;
    }
    if (PChar->isDead())
    {
        return endSit(bot, packets, "died");
    }
    auto& trip = *bot.bazaar;
    if (trip.phase == 0)
    {
        if (!bot.activitySpot)
        {
            return endSit(bot, packets, "no spot");
        }
        if (PChar->status == xi::Status::Disappear || PChar->requestedZoneChange)
        {
            return true;
        }
        if (tick >= bot.activityUntil)
        {
            return endSit(bot, packets, "too long");
        }
        if (PChar->getZone() != bot.activitySpot->zone)
        {
            if (zoneutils::GetZone(bot.activitySpot->zone) == nullptr)
            {
                return endSit(bot, packets, "zone unloaded");
            }
            if (moveFreeOn())
            {
                const auto step = routeFree(PChar, bot.activitySpot->zone, bot.activitySpot->pos, "bazaar", tick, &bot, &packets);
                if (step == RouteMove::Kept)
                {
                    return endSit(bot, packets, "meet");
                }
                if (step == RouteMove::Failed)
                {
                    return endSit(bot, packets, "no path");
                }
                if (step != RouteMove::Arrived)
                {
                    return true;
                }
            }
            else
            {
                if (meetErrandWaits(bot, "bazaar"))
                {
                    return endSit(bot, packets, "meet");
                }
                travel(PChar, bot.activitySpot->zone, bot.activitySpot->pos, "bazaar");
                return true;
            }
        }
        if (distance(PChar->loc.p, bot.activitySpot->pos) > kStandNear)
        {
            if (bot.sitting)
            {
                setSitting(bot, packets, false);
                return true;
            }
            walkTo(PChar, bot.activitySpot->pos, kStandNear, tick, "a bazaar", &bot, &packets);
            return true;
        }
        auto* PZone = PChar->loc.zone;
        // A town-life spot is already off the counter. The Jeuno row picker would move it.
        if (!trip.fixed && PZone != nullptr && (nearLine(PChar->getZone(), bot.activitySpot->pos) || nearNpc(PZone, bot.activitySpot->pos) ||
                                 nearSeller(PZone, bot.activitySpot->pos, PChar->id)))
        {
            trip.tried = static_cast<uint8>(trip.tried | static_cast<uint8>(1u << trip.spot));
            if (const auto next = pickSpot(PChar, PChar->getZone(), trip.tried))
            {
                trip.spot       = *next;
                trip.spotLogged = false;
                takeHold(bot.charId, PChar->getZone(), *next);
                bot.activitySpot = Place{ PChar->getZone(), spotPos(PChar->getZone(), *next) };
                return true;
            }
            return endSit(bot, packets, "no spot");
        }
        if (!trip.spotLogged)
        {
            const auto& pos = bot.activitySpot->pos;
            ShowInfoFmt("bots: {} bazaar spot {} ({:.2f}, {:.2f}, {:.2f})", bot.name, zoneLabel(PChar->getZone()), pos.x, pos.y, pos.z);
            trip.spotLogged = true;
        }
        if (bot.sitting)
        {
            setSitting(bot, packets, false);
            return true;
        }
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        // NPC_REACH_FIX: a row spot has a way to face. A town-life sit has none.
        if (npcReachFixOn() && !trip.fixed)
        {
            PChar->loc.p.rotation = bot.activitySpot->pos.rotation;
            PChar->updatemask |= UPDATE_POS;
        }
        trip.phase = kPhaseComment;
        return true;
    }

    if (PChar->isInEvent())
    {
        return true;
    }

    if (trip.phase == kPhaseComment)
    {
        sendComment(bot, packets);
        trip.phase = kPhaseMenu;
        return true;
    }
    if (trip.phase == kPhaseMenu)
    {
        sendMenu(bot, packets);
        trip.slot    = 1;
        trip.scanned = false;
        trip.phase   = kPhasePrice;
        return true;
    }
    if (trip.phase == kPhasePrice)
    {
        if (!trip.scanned)
        {
            fillQuotes(bot, PChar);
            scanOthers(bot, PChar);
            trip.scanned = true;
        }
        auto* PBag = PChar->getStorage(xi::Container::Inventory);
        if (PBag == nullptr)
        {
            return endSit(bot, packets, "no inventory");
        }
        // Pricing does not take a slot. A full bag is still listed: the sale is what frees one.
        // Rods, bait, HELM tools, medicines, and this bot's craft materials stay unpriced.
        while (trip.slot <= PBag->GetSize())
        {
            const auto slot  = trip.slot;
            auto*      PItem = PBag->GetItem(slot);
            if (PItem == nullptr)
            {
                ++trip.slot;
                continue;
            }
            const auto list  = listsItem(bot, PChar, PItem);
            const auto price = list ? finalPrice(bot, PItem->getID(), PItem->getBasePrice()) : 0;
            if (!list || price == 0)
            {
                if (PItem->getCharPrice() != 0)
                {
                    sendSlotPrice(bot, packets, slot, 0);
                    ++trip.slot;
                    return true;
                }
                ++trip.slot;
                continue;
            }
            sendSlotPrice(bot, packets, slot, price);
            if (PItem->getCharPrice() == price)
            {
                ++trip.listed;
                gPriced.insert(bot.charId);
            }
            ++trip.slot;
            return true;
        }
        trip.phase = kPhasePublish;
        return true;
    }
    if (trip.phase == kPhasePublish)
    {
        sendPublish(bot, packets);
        if (trip.listed == 0)
        {
            return endSit(bot, packets, "nothing to sell");
        }
        gPriced.insert(PChar->id);
        ShowInfoFmt("bots: {} opens a bazaar at {} ({} items)", bot.name, zoneLabel(PChar->getZone()), static_cast<int>(trip.listed));
        armWatch(bot, PChar);
        trip.until        = tick + sitLength();
        bot.activityUntil = trip.until;
        trip.phase        = kPhaseSit;
        if (!bot.sitting)
        {
            setSitting(bot, packets, true);
        }
        return true;
    }

    // Sitting, and a real player is on this spot: stand and take another one on the row.
    // A town-life sit steps aside itself. This row only exists in Jeuno.
    if (interactionsOn() && !trip.fixed)
    {
        if (const auto* POn = realPlayerAt(PChar->getZone(), PChar->loc.p, 2.0f); POn != nullptr && trip.spot < 8)
        {
            const auto tried = static_cast<uint8>(trip.tried | static_cast<uint8>(1u << trip.spot));
            if (const auto next = pickSpot(PChar, PChar->getZone(), tried))
            {
                if (bot.sitting)
                {
                    setSitting(bot, packets, false);
                }
                trip.tried       = tried;
                trip.spot        = *next;
                trip.phase       = 0;
                trip.spotLogged  = false;
                takeHold(bot.charId, PChar->getZone(), *next);
                bot.activitySpot = Place{ PChar->getZone(), spotPos(PChar->getZone(), *next) };
                ShowInfoFmt("bots: {} yields spot with {}", bot.name, POn->getName());
                noteInteraction("spot");
                return true;
            }
        }
    }

    if (!PChar->hasBazaar())
    {
        gPriced.erase(PChar->id);
        gOthers.erase(bot.charId);
        return endSit(bot, packets, "sold out");
    }
    if (tick >= trip.until)
    {
        return endSit(bot, packets, "time");
    }
    watchSales(bot, PChar);
    if (!PChar->hasBazaar())
    {
        gPriced.erase(PChar->id);
        gOthers.erase(bot.charId);
        return endSit(bot, packets, "sold out");
    }
    if (!bot.sitting)
    {
        setSitting(bot, packets, true);
    }
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
    return true;
}

void bazaarRelease(const uint32 charId)
{
    std::erase_if(gHolds, [&](const SpotHold& hold) { return hold.charId == charId; });
    gOthers.erase(charId);
}

auto bazaarSitting(const Bot& bot, const CCharEntity* PChar) -> bool
{
    return (bot.activity == Activity::Bazaar || bot.townBazaar) && bot.bazaar && bot.bazaar->phase >= kPhaseSit && PChar != nullptr && PChar->hasBazaar();
}

void bazaarShut(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->isInEvent())
    {
        return;
    }
    if (!PChar->isSettingBazaarPrices && !PChar->hasBazaar())
    {
        return;
    }
    // Same order a client uses to take the bazaar down: open the price menu, clear every price, publish.
    if (!PChar->isSettingBazaarPrices && PChar->hasBazaar())
    {
        sendMenu(bot, packets);
    }
    if (auto* PBag = PChar->getStorage(xi::Container::Inventory); PBag != nullptr)
    {
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            if (const auto* PItem = PBag->GetItem(slot); PItem != nullptr && PItem->getCharPrice() != 0)
            {
                sendSlotPrice(bot, packets, slot, 0);
            }
        }
    }
    if (PChar->isSettingBazaarPrices)
    {
        sendPublish(bot, packets);
    }
    gPriced.erase(PChar->id);
    gOthers.erase(bot.charId);
}

void bazaarCloseMenu(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar == nullptr || !PChar->isSettingBazaarPrices || PChar->isInEvent())
    {
        return;
    }
    sendPublish(bot, packets);
}

auto bazaarHoldZone(CCharEntity* PChar, const xi::ZoneId zone, const position_t& pos, const char* source) -> bool
{
    // gPriced is empty unless a sit priced something, so a server with BAZAAR off never waits here.
    // A sit that was turned off still clears on the next zone change.
    if (PChar == nullptr || !gPriced.contains(PChar->id))
    {
        return false;
    }
    if (!PChar->hasBazaar() && !PChar->isSettingBazaarPrices)
    {
        gPriced.erase(PChar->id);
        return false;
    }
    if (PChar->getZone() == zone)
    {
        return false;
    }
    gLeave[PChar->id]    = Place{ zone, pos };
    gLeaveWhy[PChar->id] = source != nullptr ? source : "travel";
    return true;
}

auto bazaarHeldZone(const CCharEntity* PChar) -> std::optional<Place>
{
    if (PChar == nullptr)
    {
        return std::nullopt;
    }
    const auto it = gLeave.find(PChar->id);
    if (it == gLeave.end())
    {
        return std::nullopt;
    }
    return it->second;
}

auto bazaarHeldSource(const uint32 charId) -> std::string
{
    const auto it = gLeaveWhy.find(charId);
    if (it == gLeaveWhy.end() || it->second.empty())
    {
        return "travel";
    }
    return it->second;
}

void bazaarDropHold(const uint32 charId)
{
    gLeave.erase(charId);
    gLeaveWhy.erase(charId);
}

auto bazaarClearForTravel(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->isInEvent())
    {
        return false;
    }
    if (!PChar->isSettingBazaarPrices && PChar->hasBazaar())
    {
        sendMenu(bot, packets);
    }
    if (auto* PBag = PChar->getStorage(xi::Container::Inventory); PBag != nullptr)
    {
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            if (const auto* PItem = PBag->GetItem(slot); PItem != nullptr && PItem->getCharPrice() != 0)
            {
                sendSlotPrice(bot, packets, slot, 0);
            }
        }
    }
    if (PChar->isSettingBazaarPrices)
    {
        sendPublish(bot, packets);
    }
    gPriced.erase(PChar->id);
    gOthers.erase(bot.charId);
    ShowInfoFmt("bots: {} closes the bazaar: leaving", bot.name);
    return true;
}

} // namespace bots
