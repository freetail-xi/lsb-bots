//
// Auction house: deposit surplus when Freetail's storehouse is loaded, otherwise list
// on a player book, collect the delivery box, and bid when AH_BUY is on.
//
//   The bot sends the same client packets a player does (0x04D, 0x04E). This file never
//   writes auction_house or gil. The storehouse is on when freetail_storehouse_prices has
//   rows and the module has zeroed the AH fee settings. A deposit is paid on the spot (the
//   typed price is ignored) and a bid pays the stock price. The quote is that table's curve,
//   read once, not sale history. Otherwise the player book remains: median, floor, ceiling,
//   fee, and a later delivery-box collect.
//   Open asking prices are not read. AH_ENABLED false does nothing. AH_BUY false does not bid.
//   With PLAYER_ITEMS off, prepare and restock keep the phase 1 grants.
//   With PLAYER_ITEMS on, a missed bid is not granted.
//

#include "bots.h"
#include "bot_route.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/macros.h"
#include "common/settings.h"
#include "common/utils.h"

#include "data/enums/item_flag.h"
#include "data/enums/zone_misc.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/items.h"
#include "map/items/item.h"
#include "map/items/item_usable.h"
#include "map/packet_system.h"
#include "map/packets/c2s/0x04d_pbx.h"
#include "map/packets/c2s/0x04e_auc.h"
#include "map/universal_container.h"
#include "map/utils/charutils.h"
#include "map/utils/itemutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <deque>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace bots
{

namespace
{

constexpr float    kCounterNear = 3.0f;
constexpr uint32   kPriceMax    = 999999999;
constexpr auto     kHistFor     = std::chrono::minutes(10); // one history read serves the trip and the bag checks
constexpr auto     kBookFor     = std::chrono::seconds(60);
constexpr auto     kHouseRetry  = std::chrono::hours(1); // a failed storehouse lookup is not retried every minute
constexpr auto     kTripCap     = std::chrono::minutes(20);
constexpr int      kCollectMax  = 128; // one trip will not drain a runaway queue forever
constexpr uint16   kSickle      = 1020;
constexpr uint16   kHatchet     = 1021;
constexpr uint16   kPickaxe     = 605;
constexpr uint16   kAutomatonOil = 18731;
constexpr uint32   kDepositPercent = 90; // storehouse.cpp: deposit is 90% of the price after this unit lands
constexpr auto     kHouseName      = "Storehouse";

// Nation markets, then Lower Jeuno. Adoulin and Whitegate are not in this list.
struct City
{
    uint16      zone;
    float       x;
    float       y;
    float       z;
    const char* name;
};

constexpr City kCities[] = {
    { 230, 8.929f, 1.699f, -31.030f, "Southern San d'Oria" },
    { 235, -333.986f, -15.301f, -52.231f, "Bastok Markets" },
    { 241, 63.278f, -3.625f, -132.257f, "Windurst Woods" },
    { 245, -16.089f, -0.101f, -32.041f, "Lower Jeuno" },
};

struct History
{
    timer::time_point   at{};
    std::vector<uint32> sales; // newest first, completed sales only
    uint32              newestSeller{};
    bool                known{};
};

struct Book
{
    timer::time_point        at{};
    uint32                   total{};
    std::map<uint32, uint32> bots;
    std::map<uint32, uint32> items;
    bool                     ok{};
};

struct Tally
{
    uint32 trips{};
    uint32 listed{};
    uint32 bought{};
    uint32 gilOut{};
    uint32 gilIn{};
    uint32 fees{};
    uint32 failed{};
};

struct Post
{
    uint8  slot{};
    uint16 item{};
    uint32 qty{};
    bool   stack{};
    uint32 price{};
    bool   fromSingle{};
    bool   ok{};
};

enum class BidKind : uint8
{
    Mat,
    Ammo,
    Gear,
};

struct Offer
{
    uint16  item{};
    uint32  qty{ 1 };
    bool    stack{};
    uint32  price{};
    BidKind kind{ BidKind::Mat };
};

// Real-player open rows, counted without the price column. Cached like the bot book.
struct PlayerOpen
{
    timer::time_point at{};
    uint32            n{};
    bool              known{};
};

// One row of freetail_storehouse_prices. The live price is computed from stock, the same way storehouse.cpp does.
struct HousePrice
{
    uint32 base{};
    uint32 floor{};
    uint32 refStock{};
    uint32 depositCap{}; // 0 = no cap
};

struct HouseTable
{
    timer::time_point                      at{};
    std::unordered_map<uint32, HousePrice> rows;
    bool                                   known{};  // loaded once; the module does not reload either
    bool                                   absent{}; // no such table; do not query it again
};

// Seller-0 storehouse stock. Cached like gPlayers: bag and gear checks reuse it, a bid refreshes it.
struct HouseStock
{
    timer::time_point at{};
    uint32            n{};
    bool              known{};
};

Tally                           gTally;
Book                            gBook;
HouseTable                      gHouse;
std::map<uint32, History>       gHist;
std::map<uint32, PlayerOpen>    gPlayers;
std::map<uint32, HouseStock>    gStock;
std::deque<timer::time_point>   gStarts;

auto selling() -> bool
{
    return settingOr<bool>("bots.AH_ENABLED", false) && settingOr<bool>("bots.AH_SELL", true);
}

auto buying() -> bool
{
    return settingOr<bool>("bots.AH_ENABLED", false) && settingOr<bool>("bots.AH_BUY", false);
}

auto gilOf(CCharEntity* PChar) -> uint32
{
    auto*       PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    const auto* PGil = PBag != nullptr ? PBag->GetItem(0) : nullptr;
    return PGil != nullptr ? PGil->getQuantity() : 0;
}

auto itemLabel(const uint16 id) -> std::string
{
    if (const auto* PItem = xi::items::lookup(id); PItem != nullptr)
    {
        return prettyName(PItem->getName());
    }
    return fmt::format("item {}", id);
}

auto keepAll(const Bot& bot, const uint16 id) -> bool
{
    if (knownFishingRod(id) || knownFishingBait(id))
    {
        return true;
    }
    if (id == kEchoDrops || id == kSilentOil || id == kPrismPowder || id == kAutomatonOil || id == static_cast<uint16>(ITEMID::SHIHEI) ||
        id == kSickle || id == kHatchet || id == kPickaxe)
    {
        return true;
    }
    return bot.ammoId != 0 && id == bot.ammoId;
}

// Craft ingredients, the current wanted item, and a farm that has not finished yet.
// Anything else is surplus down to zero. Crystals of this bot's craft are ingredients.
auto reserveOf(const Bot& bot, const uint16 id) -> uint32
{
    if (keepAll(bot, id))
    {
        return UINT32_MAX;
    }
    // One stack of the food this job eats. The rest of a cook's dishes can be listed.
    uint32 keep = foodReserve(bot.entity(), id);
    if (ownsCraftMaterial(bot, id) || id == bot.wantedItem)
    {
        const auto craft = settingOr<uint32>("bots.AH_KEEP", 3);
        if (craft > keep)
        {
            keep = craft;
        }
    }
    if (id == bot.farmItem && bot.farmGoal > keep)
    {
        keep = bot.farmGoal;
    }
    return keep;
}

auto equipped(CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (PChar == nullptr || PItem == nullptr)
    {
        return false;
    }
    for (uint8 slot = 0; slot < 16; ++slot)
    {
        if (static_cast<const CItem*>(PChar->getEquip(static_cast<SLOTTYPE>(slot))) == PItem)
        {
            return true;
        }
    }
    return false;
}

auto blocked(const CItem* PItem) -> bool
{
    if (PItem == nullptr || PItem->isType(ITEM_CURRENCY) || PItem->isType(ITEM_LINKSHELL) || PItem->isBusy())
    {
        return true;
    }
    if (PItem->hasFlag(xi::ItemFlag::NoAuction) || PItem->getAHCat() == 0)
    {
        return true;
    }
    if (PItem->isSubType(ITEM_CHARGED))
    {
        const auto* used = static_cast<const CItemUsable*>(PItem);
        if (used->getCurrentCharges() < used->getMaxCharges())
        {
            return true;
        }
    }
    return false;
}

auto histKey(const uint16 item, const bool stack) -> uint32
{
    return static_cast<uint32>(item) | (stack ? 0x10000u : 0u);
}

// Last 10 completed sales, the rows the client shows. buyer_name IS NULL is an open floor and is not selected.
auto history(const uint16 item, const bool stack) -> const History&
{
    auto& row = gHist[histKey(item, stack)];
    const auto now = timer::now();
    if (row.known && now - row.at < kHistFor)
    {
        return row;
    }
    row.sales.clear();
    row.newestSeller = 0;
    row.at           = now;
    const auto rows = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT sale, seller FROM auction_house "
                                "WHERE itemid = ? AND stack = ? AND buyer_name IS NOT NULL "
                                "ORDER BY sell_date DESC LIMIT 10",
                                item, stack ? 1 : 0);
    }());
    if (!rows)
    {
        row.known = false;
        return row;
    }
    row.known = true;
    FOR_DB_MULTIPLE_RESULTS(rows)
    {
        if (row.sales.empty())
        {
            row.newestSeller = rows->get<uint32>("seller");
        }
        row.sales.push_back(rows->get<uint32>("sale"));
    }
    return row;
}

auto medianOf(std::vector<uint32> sales) -> uint32
{
    if (sales.empty())
    {
        return 0;
    }
    std::ranges::sort(sales);
    const auto n = sales.size();
    if (n % 2 == 1)
    {
        return sales[n / 2];
    }
    return static_cast<uint32>((static_cast<uint64>(sales[n / 2 - 1]) + sales[n / 2]) / 2);
}

auto scale(const uint32 value, const uint32 mult) -> uint32
{
    const auto raw = static_cast<uint64>(value) * mult;
    return static_cast<uint32>(std::min<uint64>(raw, kPriceMax));
}

auto houseKey(const uint16 item, const bool stack) -> uint32
{
    return (static_cast<uint32>(item) << 1) | (stack ? 1u : 0u);
}

// True when the table is in this database. A failed lookup is nullopt, not "missing":
// the missing-table SELECT would log an error every time it was retried.
auto houseTablePresent() -> std::optional<bool>
{
    const auto rows = db::preparedStmt("SELECT 1 AS n FROM information_schema.tables "
                                       "WHERE table_schema = DATABASE() AND table_name = 'freetail_storehouse_prices' LIMIT 1");
    if (!rows)
    {
        return std::nullopt;
    }
    return rows->rowsCount() > 0;
}

// Loaded once, when the auction path first asks. storehouse.cpp reads the same table in OnInit and
// never again, so a later edit must not move the bot's curve off the module's. A missing table is
// remembered. A failed lookup waits kHouseRetry instead of logging every minute.
auto loadHouse() -> const HouseTable&
{
    if (gHouse.known || gHouse.absent)
    {
        return gHouse;
    }
    const auto now = timer::now();
    if (gHouse.at != timer::time_point{} && now - gHouse.at < kHouseRetry)
    {
        return gHouse;
    }
    gHouse.at = now;

    const auto present = houseTablePresent();
    if (!present)
    {
        return gHouse;
    }
    if (!*present)
    {
        gHouse.absent = true;
        return gHouse;
    }

    const auto rows = db::preparedStmt("SELECT itemid, stack, base, floor, ref_stock, deposit_cap FROM freetail_storehouse_prices");
    if (!rows)
    {
        return gHouse;
    }
    gHouse.rows.clear();
    gHouse.known = true;
    FOR_DB_MULTIPLE_RESULTS(rows)
    {
        const auto item  = rows->get<uint16>("itemid");
        const auto stack = rows->get<uint8>("stack") != 0;
        gHouse.rows[houseKey(item, stack)] = HousePrice{
            rows->get<uint32>("base"),
            rows->get<uint32>("floor"),
            rows->get<uint32>("ref_stock"),
            rows->get<uint32>("deposit_cap"),
        };
    }
    if (!gHouse.rows.empty())
    {
        ShowInfoFmt("bots: storehouse prices loaded ({} rows). A deposit is paid immediately", gHouse.rows.size());
    }
    return gHouse;
}

// The module sets every fee to 0 only after it has loaded prices. Rows left behind by dbtool,
// or a table the module never loaded, keep the player-book fees and the player-book rules.
auto houseFeesCleared() -> bool
{
    return settings::get<uint32>("map.AH_BASE_FEE_SINGLE") == 0 && settings::get<uint32>("map.AH_BASE_FEE_STACKS") == 0 &&
           settings::get<float>("map.AH_TAX_RATE_SINGLE") == 0.f && settings::get<float>("map.AH_TAX_RATE_STACKS") == 0.f;
}

auto houseOn() -> bool
{
    if (!houseFeesCleared())
    {
        return false;
    }
    const auto& table = loadHouse();
    return table.known && !table.rows.empty();
}

auto findHouse(const uint16 item, const bool stack) -> const HousePrice*
{
    const auto& table = loadHouse();
    const auto  it    = table.rows.find(houseKey(item, stack));
    return it == table.rows.end() ? nullptr : &it->second;
}

// price(stock) = max(floor, base * (125 - min(100, 100 * stock / ref)) / 125). Matches storehouse.cpp.
auto priceAt(const HousePrice& row, const uint32 stock) -> uint32
{
    const uint32 ref    = std::max<uint32>(1, row.refStock);
    const uint32 step   = std::min<uint32>(100, 100 * stock / ref);
    const uint64 curved = static_cast<uint64>(row.base) * (125 - step) / 125;
    return std::max<uint32>(row.floor, static_cast<uint32>(curved));
}

// Paid at the stock AFTER this deposit, then 90%, then the cap. At least 1. Matches storehouse.cpp.
auto depositAt(const HousePrice& row, const uint32 stockBefore) -> uint32
{
    uint64 pay = static_cast<uint64>(priceAt(row, stockBefore + 1)) * kDepositPercent / 100;
    if (row.depositCap > 0)
    {
        pay = std::min<uint64>(pay, row.depositCap);
    }
    return static_cast<uint32>(std::max<uint64>(1, pay));
}

// House rows only. "Price now" history lines have a buyer name, so they are not stock.
// fresh false reuses the last count for kBookFor, the same window as playerOpen. A bid and a
// deposit pass fresh true so the price they send is the shelf right now.
auto stockOf(const uint16 item, const bool stack, const bool fresh) -> std::optional<uint32>
{
    auto&      row = gStock[houseKey(item, stack)];
    const auto now = timer::now();
    if (!fresh && row.known && now - row.at < kBookFor)
    {
        return row.n;
    }
    const auto rows = db::preparedStmt("SELECT COUNT(*) AS n FROM auction_house "
                                       "WHERE itemid = ? AND stack = ? AND seller = 0 AND seller_name = ? AND buyer_name IS NULL",
                                       item, stack ? 1 : 0, kHouseName);
    if (!rows)
    {
        row.known = false;
        return std::nullopt;
    }
    uint32 n = 0;
    FOR_DB_SINGLE_RESULT(rows)
    {
        n = rows->get<uint32>("n");
    }
    row.n     = n;
    row.at    = now;
    row.known = true;
    return n;
}

// The gil a deposit of this form pays right now. 0 means the storehouse does not take this form.
// The packet price is ignored; this is what we expect, and the gil that actually arrives is what we record.
auto housePay(const uint16 item, const bool stack) -> uint32
{
    const auto* row = findHouse(item, stack);
    if (row == nullptr)
    {
        return 0;
    }
    const HousePrice price = *row;
    const auto       stock = stockOf(item, stack, true);
    return depositAt(price, stock ? *stock : 0u);
}

// What a bid must offer. 0 means do not bid: no row, no readable stock, or the shelf is down to the reserve.
// Bidding this exact price pays this price. A higher bid would still pay only this price.
// fresh false is the bag and gear checks. The bid itself passes true.
auto houseBuy(const uint16 item, const bool stack, const bool fresh) -> uint32
{
    const auto* row = findHouse(item, stack);
    if (row == nullptr)
    {
        return 0;
    }
    const HousePrice price = *row;
    const auto       stock = stockOf(item, stack, fresh);
    if (!stock)
    {
        return 0;
    }
    // One bid takes one unit. Leave AH_PLAYER_RESERVE on the shelf so a player can still buy one.
    const auto reserve = settingOr<uint32>("bots.AH_PLAYER_RESERVE", 1);
    if (*stock <= reserve)
    {
        return 0;
    }
    const auto cost = priceAt(price, *stock);
    if (cost < 1 || cost > kPriceMax)
    {
        return 0;
    }
    return cost;
}

auto priced(const uint16 item, const uint32 base) -> bool
{
    if (houseOn())
    {
        return findHouse(item, false) != nullptr || findHouse(item, true) != nullptr;
    }
    if (base > 0)
    {
        return true;
    }
    return !history(item, false).sales.empty() || !history(item, true).sales.empty();
}

// Open bot listings. Refreshed on a timer for the bag checks, and forced once when a trip lists.
auto openBook(const bool force) -> const Book&
{
    const auto now = timer::now();
    if (!force && gBook.ok && now - gBook.at < kBookFor)
    {
        return gBook;
    }
    gBook.bots.clear();
    gBook.items.clear();
    gBook.total = 0;
    gBook.at    = now;
    const auto rows = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT a.seller, a.itemid, a.stack, COUNT(*) AS n FROM auction_house a "
                                "INNER JOIN bot_pool p ON p.charid = a.seller "
                                "WHERE a.sale = 0 AND a.buyer_name IS NULL "
                                "GROUP BY a.seller, a.itemid, a.stack");
    }());
    if (!rows)
    {
        gBook.ok = false;
        return gBook;
    }
    gBook.ok = true;
    FOR_DB_MULTIPLE_RESULTS(rows)
    {
        const auto n      = rows->get<uint32>("n");
        const auto seller = rows->get<uint32>("seller");
        const auto item   = rows->get<uint16>("itemid");
        const auto stack  = rows->get<uint8>("stack") != 0;
        gBook.bots[seller] += n;
        gBook.items[histKey(item, stack)] += n;
        gBook.total += n;
    }
    return gBook;
}

auto bookCount(const std::map<uint32, uint32>& table, const uint32 key) -> uint32
{
    const auto it = table.find(key);
    return it == table.end() ? 0u : it->second;
}

auto feeFor(const uint32 price, const bool stack) -> uint32
{
    const auto base = settings::get<uint32>(stack ? "map.AH_BASE_FEE_STACKS" : "map.AH_BASE_FEE_SINGLE");
    const auto rate = settings::get<float>(stack ? "map.AH_TAX_RATE_STACKS" : "map.AH_TAX_RATE_SINGLE");
    const auto raw  = static_cast<uint32>(static_cast<float>(base) + (static_cast<float>(price) * rate / 100.0f));
    return std::clamp<uint32>(raw, 0, settings::get<uint32>("map.AH_MAX_FEE"));
}

// Median of the last 10 sales of this item and stack flag. No stack history uses single median times stack size.
// No history at all uses BaseSell times AH_NPC_FACTOR, times the quantity posted, so a stack is not priced as one item.
// The floor is that same quantity times BaseSell, so a stack cannot be vendored for a profit. The ceiling is
// BaseSell times AH_PRICE_CEILING_MULT on the listing. The floor wins when the two disagree. Phase 1 does not undercut.
// A real player's newest sale is applied after the ceiling, so the listing is not under that sale.
auto quoteFor(const uint16 item, const bool stack, const uint32 stackSize, const uint32 base) -> std::pair<uint32, bool>
{
    const auto  qty        = stack ? std::max<uint32>(stackSize, 1) : 1u;
    const auto* hist       = &history(item, stack);
    bool        fromSingle = false;
    uint32      price      = 0;
    uint32      seller     = 0;
    uint32      newest     = 0;
    if (hist->sales.empty() && stack)
    {
        const auto& single = history(item, false);
        if (!single.sales.empty())
        {
            fromSingle = true;
            seller     = single.newestSeller;
            newest     = single.sales.front();
            price      = scale(medianOf(single.sales), qty);
        }
    }
    else if (!hist->sales.empty())
    {
        seller = hist->newestSeller;
        newest = hist->sales.front();
        price  = medianOf(hist->sales);
    }
    if (price == 0 && !fromSingle)
    {
        if (base == 0)
        {
            return { 0, false };
        }
        price = scale(scale(base, settingOr<uint32>("bots.AH_NPC_FACTOR", 10)), qty);
    }
    uint32 floor = 0;
    if (base > 0)
    {
        floor                = scale(scale(base, settingOr<uint32>("bots.AH_PRICE_FLOOR_MULT", 1)), qty);
        const auto ceiling   = scale(base, settingOr<uint32>("bots.AH_PRICE_CEILING_MULT", 40));
        if (price < floor)
        {
            price = floor;
        }
        if (ceiling > 0 && price > ceiling)
        {
            price = std::max(floor, ceiling);
        }
    }
    if (seller != 0 && !isPoolChar(seller))
    {
        const auto least = fromSingle ? scale(newest, qty) : newest;
        if (price < least)
        {
            price = std::min(least, kPriceMax);
        }
    }
    if (price > kPriceMax)
    {
        price = kPriceMax;
    }
    if (price < 1)
    {
        return { 0, false };
    }
    return { price, fromSingle };
}

// Storehouse: this form has a price row. Player book: a history or a BaseSell floor, same as priced().
auto formOk(const uint16 item, const bool stack, const uint32 base) -> bool
{
    if (houseOn())
    {
        return findHouse(item, stack) != nullptr;
    }
    return priced(item, base);
}

// Storehouse payout for one deposit of this form. Player book: quoteFor. fromSingle stays false on a deposit.
auto postPrice(const uint16 item, const bool stack, const uint32 stackSize, const uint32 base) -> std::pair<uint32, bool>
{
    if (houseOn())
    {
        return { housePay(item, stack), false };
    }
    return quoteFor(item, stack, stackSize, base);
}

void noteFail(Bot& bot, const char* reason, const bool once)
{
    if (once)
    {
        if (std::string_view(reason) == "fee" && bot.ahFeeNoted)
        {
            return;
        }
        if (std::string_view(reason) == "zone" && bot.ahZoneNoted)
        {
            return;
        }
        if (std::string_view(reason) == "fee")
        {
            bot.ahFeeNoted = true;
        }
        if (std::string_view(reason) == "zone")
        {
            bot.ahZoneNoted = true;
        }
    }
    ++gTally.failed;
    ShowInfoFmt("bots: {} skips the auction house: {}", bot.name, reason);
}

auto cityOf(const uint16 zone) -> const City*
{
    for (const auto& city : kCities)
    {
        if (city.zone == zone)
        {
            return &city;
        }
    }
    return nullptr;
}

auto reachable(const City& city) -> bool
{
    const auto zone = static_cast<xi::ZoneId>(city.zone);
    if (afterEra(city.zone) || !zoneutils::CanZoneUseMisc(zone, xi::ZoneMisc::AuctionHouse))
    {
        return false;
    }
    if (zoneutils::GetZone(zone) != nullptr)
    {
        return true;
    }
    const auto port = zonePort(zone);
    return splitMode() && port != 0 && port != mapPort();
}

auto pickCity(CCharEntity* PChar) -> const City*
{
    if (const auto* here = cityOf(static_cast<uint16>(PChar->getZone())); here != nullptr && reachable(*here))
    {
        return here;
    }
    const auto nation = static_cast<uint8>(PChar->profile.nation);
    const auto home   = nation == 0 ? static_cast<uint16>(230) : nation == 1 ? static_cast<uint16>(235) : nation == 2 ? static_cast<uint16>(241) : static_cast<uint16>(245);
    if (const auto* city = cityOf(home); city != nullptr && reachable(*city))
    {
        return city;
    }
    if (const auto* jeuno = cityOf(245); jeuno != nullptr && reachable(*jeuno))
    {
        return jeuno;
    }
    for (const auto& city : kCities)
    {
        if (reachable(city))
        {
            return &city;
        }
    }
    return nullptr;
}

auto counterPos(const City& city) -> position_t
{
    position_t pos{};
    pos.x = city.x;
    pos.y = city.y;
    pos.z = city.z;
    return pos;
}

auto findCounter(CCharEntity* PChar) -> CNpcEntity*
{
    if (PChar->loc.zone == nullptr)
    {
        return nullptr;
    }
    CNpcEntity* found = nullptr;
    float       best  = 0.0f;
    PChar->loc.zone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (PNpc == nullptr || prettyName(PNpc->getName()) != "Auction Counter")
            {
                return;
            }
            const float dist = distance(PChar->loc.p, PNpc->loc.p);
            if (found == nullptr || dist < best)
            {
                found = PNpc;
                best  = dist;
            }
        });
    return found;
}

auto deliveryWaiting(const uint32 charId) -> bool
{
    const auto rows = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT slot FROM delivery_box WHERE charid = ? AND box = 1 LIMIT 1", charId);
    }());
    return rows && rows->rowsCount() > 0;
}

auto capsAllow(const Book& book, const uint32 charId, const uint16 item, const bool stack) -> bool
{
    if (!book.ok)
    {
        return false;
    }
    if (book.total >= settingOr<uint32>("bots.AH_LISTINGS_TOTAL", 400))
    {
        return false;
    }
    if (bookCount(book.bots, charId) >= settingOr<uint32>("bots.AH_LISTINGS_PER_BOT", 2))
    {
        return false;
    }
    return bookCount(book.items, histKey(item, stack)) < settingOr<uint32>("bots.AH_LISTINGS_PER_ITEM", 3);
}

// True when this stack can be posted. Caps are the live book; the bag check passes false so a full book
// still walks in to collect, then refuses the listing.
auto canPost(const Bot& bot, CCharEntity* PChar, const CItem* PItem, const bool asStack, const bool checkCaps) -> bool
{
    if (!selling() || blocked(PItem) || equipped(PChar, PItem))
    {
        return false;
    }
    const auto id   = PItem->getID();
    const auto have = static_cast<uint32>(charutils::getItemCount(PChar, id));
    const auto keep = reserveOf(bot, id);
    if (have <= keep || !formOk(id, asStack, PItem->getBasePrice()))
    {
        return false;
    }
    if (asStack)
    {
        const auto size = PItem->getStackSize();
        if (size <= 1 || PItem->getQuantity() != size || have < size || have - size < keep)
        {
            return false;
        }
    }
    else if (PItem->getQuantity() < 1 || have - 1 < keep)
    {
        return false;
    }
    // A deposit is not an open listing, so the player-book caps do not apply to it.
    // How many of those deposits the bag holds back is houseSoon, not this check.
    if (!checkCaps || houseOn())
    {
        return true;
    }
    return capsAllow(openBook(false), bot.charId, id, asStack);
}

// The next few house deposits, in the order choosePost would send them (stacks, then singles).
// One deposit per trip, so AH_LISTINGS_PER_BOT (default 2) is a trip or two of stock. Everything
// past that can go to a vendor or the purge. The book caps never fill on a deposit, and keeping
// every priced stack is how the bag stays full.
auto houseSoon(const Bot& bot, CCharEntity* PChar, const CItem* needle) -> bool
{
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr || needle == nullptr)
    {
        return false;
    }
    const auto hold = settingOr<uint32>("bots.AH_LISTINGS_PER_BOT", 2);
    if (hold == 0)
    {
        return false;
    }
    uint32 place = 0;
    for (int pass = 0; pass < 2; ++pass)
    {
        const bool asStack = pass == 0;
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            const auto* PItem = PBag->GetItem(slot);
            if (PItem == nullptr)
            {
                continue;
            }
            // A stack was already counted on the first pass. Do not count it again as a single.
            if (!asStack && canPost(bot, PChar, PItem, true, false))
            {
                continue;
            }
            if (!canPost(bot, PChar, PItem, asStack, false))
            {
                continue;
            }
            if (place >= hold)
            {
                return false;
            }
            if (PItem == needle)
            {
                return true;
            }
            ++place;
        }
    }
    return false;
}

auto hasSurplus(const Bot& bot, CCharEntity* PChar) -> bool
{
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr || !selling())
    {
        return false;
    }
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (PItem != nullptr && (canPost(bot, PChar, PItem, true, false) || canPost(bot, PChar, PItem, false, false)))
        {
            return true;
        }
    }
    return false;
}

void sendPbx(Bot& bot, PacketSystem& packets, const uint8 command, const int8 box, const int8 cell, const int8 itemWork, const int32 stacks)
{
    auto  packet     = makePacket<GP_CLI_COMMAND_PBX>();
    auto* post       = packet->as<GP_CLI_COMMAND_PBX>();
    post->Command    = command;
    post->BoxNo      = box;
    post->PostWorkNo = cell;
    post->ItemWorkNo = itemWork;
    post->ItemStacks = stacks;
    send(bot, packets, *packet);
}

// Pull every cell the box already has, then the queue. Gil needs no free slot. An item with a full bag stops the trip.
auto emptyBox(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    sendPbx(bot, packets, static_cast<uint8>(GP_CLI_COMMAND_PBX_COMMAND::PostOpen), -1, -1, -1, -1);
    if (PChar->UContainer == nullptr || PChar->UContainer->GetType() != UCONTAINER_RECV_DELIVERYBOX)
    {
        noteFail(bot, "zone", true);
        bot.tripReason = "zone";
        return true;
    }
    sendPbx(bot, packets, static_cast<uint8>(GP_CLI_COMMAND_PBX_COMMAND::Work), static_cast<int8>(GP_CLI_COMMAND_PBX_BOXNO::Incoming), -1, -1, -1);

    const auto before = gilOf(PChar);
    bool       blocked = false;
    auto       take    = [&](const int8 cell) -> bool
    {
        if (PChar->UContainer->IsSlotEmpty(static_cast<uint8>(cell)))
        {
            return true;
        }
        const auto* PItem = PChar->UContainer->GetItem(static_cast<uint8>(cell));
        const bool  gil   = PItem != nullptr && PItem->getID() == static_cast<uint16>(ITEMID::GIL);
        auto*       PBag  = PChar->getStorage(xi::Container::Inventory);
        if (PBag == nullptr || (!gil && PBag->GetFreeSlotsCount() == 0))
        {
            return false;
        }
        sendPbx(bot, packets, static_cast<uint8>(GP_CLI_COMMAND_PBX_COMMAND::Get), static_cast<int8>(GP_CLI_COMMAND_PBX_BOXNO::Incoming), cell, -1, -1);
        return PChar->UContainer->IsSlotEmpty(static_cast<uint8>(cell));
    };

    for (int8 cell = 0; cell < 8 && !blocked; ++cell)
    {
        if (!take(cell))
        {
            blocked = true;
        }
    }
    for (int pulled = 0; !blocked && pulled < kCollectMax; ++pulled)
    {
        const auto next = ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("SELECT itemid FROM delivery_box WHERE charid = ? AND box = 1 AND slot >= 8 ORDER BY slot ASC LIMIT 1", PChar->id);
        }());
        uint16     item = 0;
        bool       queued = false;
        FOR_DB_SINGLE_RESULT(next)
        {
            item   = next->get<uint16>("itemid");
            queued = true;
        }
        if (!queued)
        {
            break;
        }
        auto* PBag = PChar->getStorage(xi::Container::Inventory);
        if (PBag == nullptr || (item != static_cast<uint16>(ITEMID::GIL) && PBag->GetFreeSlotsCount() == 0))
        {
            blocked = true;
            break;
        }
        sendPbx(bot, packets, static_cast<uint8>(GP_CLI_COMMAND_PBX_COMMAND::Recv), static_cast<int8>(GP_CLI_COMMAND_PBX_BOXNO::Incoming), 0, 1, -1);
        if (PChar->UContainer->IsSlotEmpty(0))
        {
            break;
        }
        if (!take(0))
        {
            blocked = true;
        }
    }
    sendPbx(bot, packets, static_cast<uint8>(GP_CLI_COMMAND_PBX_COMMAND::PostClose), -1, -1, -1, -1);

    const auto after = gilOf(PChar);
    if (after > before)
    {
        const auto got = after - before;
        gTally.gilIn += got;
        ShowInfoFmt("bots: {} collects {}g from the delivery box", bot.name, got);
    }
    if (blocked)
    {
        noteFail(bot, "no slot", false);
        bot.tripReason = "no slot";
    }
    return blocked;
}

auto choosePost(Bot& bot, CCharEntity* PChar) -> Post
{
    Post best;
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return best;
    }
    const bool  house = houseOn();
    const Book* book  = nullptr;
    if (!house)
    {
        book = &openBook(true);
        if (!book->ok || book->total >= settingOr<uint32>("bots.AH_LISTINGS_TOTAL", 400) ||
            bookCount(book->bots, bot.charId) >= settingOr<uint32>("bots.AH_LISTINGS_PER_BOT", 2))
        {
            bot.tripReason = "cap";
            return best;
        }
    }
    bool sawCap = false;
    auto consider = [&](const uint8 slot, CItem* PItem, const bool asStack) -> bool
    {
        const auto id   = PItem->getID();
        const auto have = static_cast<uint32>(charutils::getItemCount(PChar, id));
        const auto keep = reserveOf(bot, id);
        const auto size = PItem->getStackSize();
        const auto base = PItem->getBasePrice();
        if (have <= keep || !formOk(id, asStack, base))
        {
            return false;
        }
        if (asStack)
        {
            if (size <= 1 || PItem->getQuantity() != size || have < size || have - size < keep)
            {
                return false;
            }
        }
        else if (PItem->getQuantity() < 1 || have - 1 < keep)
        {
            return false;
        }
        if (!house && !capsAllow(*book, bot.charId, id, asStack))
        {
            sawCap = true;
            return false;
        }
        const auto [price, fromSingle] = postPrice(id, asStack, asStack ? size : 1, base);
        if (price == 0)
        {
            return false;
        }
        best.slot       = slot;
        best.item       = id;
        best.qty        = asStack ? size : 1;
        best.stack      = asStack;
        best.price      = price;
        best.fromSingle = fromSingle;
        best.ok         = true;
        bot.tripReason.clear();
        return true;
    };
    for (int pass = 0; pass < 2 && !best.ok; ++pass)
    {
        const bool asStack = pass == 0;
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            auto* PItem = PBag->GetItem(slot);
            if (PItem == nullptr || blocked(PItem) || equipped(PChar, PItem))
            {
                continue;
            }
            if (consider(slot, PItem, asStack))
            {
                return best;
            }
        }
    }
    if (sawCap)
    {
        bot.tripReason = "cap";
    }
    return best;
}

void listOne(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    const auto post = choosePost(bot, PChar);
    if (!post.ok)
    {
        if (bot.tripReason == "cap")
        {
            noteFail(bot, "cap", false);
        }
        return;
    }
    // The storehouse sets the fee to 0 and pays the seller inside LotIn. AH_FEE_RESERVE is the player-book gate.
    if (!houseOn())
    {
        const auto fee     = feeFor(post.price, post.stack);
        const auto gil     = gilOf(PChar);
        const auto reserve = settingOr<uint32>("bots.AH_FEE_RESERVE", 1000);
        if (gil < fee || gil - fee < reserve)
        {
            noteFail(bot, "fee", true);
            bot.tripReason = "fee";
            return;
        }
        bot.ahFeeNoted = false;
    }

    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    auto* PItem = PBag != nullptr ? PBag->GetItem(post.slot) : nullptr;
    if (PItem == nullptr || PItem->getID() != post.item)
    {
        noteFail(bot, "no slot", false);
        bot.tripReason = "no slot";
        return;
    }
    const auto beforeQty = PItem->getQuantity();
    const auto beforeGil = gilOf(PChar);

    auto  ask                     = makePacket<GP_CLI_COMMAND_AUC>();
    auto* commit                  = ask->as<GP_CLI_COMMAND_AUC>();
    commit->Command               = GP_CLI_COMMAND_AUC_COMMAND::AskCommit;
    commit->Param.AskCommit.Commission    = post.price;
    commit->Param.AskCommit.ItemWorkIndex = post.slot;
    commit->Param.AskCommit.ItemNo        = post.item;
    commit->Param.AskCommit.ItemStacks    = post.stack ? 0u : 1u;
    send(bot, packets, *ask);

    auto  lot                    = makePacket<GP_CLI_COMMAND_AUC>();
    auto* listing                = lot->as<GP_CLI_COMMAND_AUC>();
    listing->Command             = GP_CLI_COMMAND_AUC_COMMAND::LotIn;
    listing->AucWorkIndex        = 0;
    listing->Param.LotIn.LimitPrice    = post.price;
    listing->Param.LotIn.ItemWorkIndex = post.slot;
    listing->Param.LotIn.ItemStacks    = post.stack ? 0u : 1u;
    send(bot, packets, *lot);

    const auto* left     = PBag->GetItem(post.slot);
    const auto  afterQty = left != nullptr && left->getID() == post.item ? left->getQuantity() : 0;
    if (afterQty >= beforeQty)
    {
        noteFail(bot, houseOn() ? "refused" : "cap", false);
        bot.tripReason = houseOn() ? "refused" : "cap";
        return;
    }
    const auto afterGil = gilOf(PChar);
    if (houseOn())
    {
        // The row belongs to the storehouse (seller 0). There is no fee and nothing to collect later.
        const auto gained = afterGil > beforeGil ? afterGil - beforeGil : 0u;
        gTally.gilIn += gained;
        ++gTally.listed;
        ShowInfoFmt("bots: {} deposits {} {} for {}", bot.name, post.qty, itemLabel(post.item), gained);
        bot.tripReason = "deposited";
        return;
    }
    const auto paid = beforeGil > afterGil ? beforeGil - afterGil : 0;
    gTally.fees += paid;
    gTally.gilOut += paid;
    ++gTally.listed;
    ShowInfoFmt("bots: {} lists {} {} at {}", bot.name, post.qty, itemLabel(post.item), post.price);
    if (post.fromSingle)
    {
        ShowInfoFmt("bots: {} priced {} from single sales", bot.name, itemLabel(post.item));
    }
    bot.tripReason = "listed";
}

// A free bot at a level that is allowed to roll the trip. Citizens, parties, and fresh jobs keep the grants.
auto buyEligible(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (!buying() || PChar == nullptr || bot.citizen || PChar->PParty != nullptr)
    {
        return false;
    }
    const auto soloBelow = settingOr<uint32>("bots.SOLO_BELOW", 10);
    if (soloBelow > 0 && static_cast<uint32>(PChar->GetMLevel()) < soloBelow)
    {
        return false;
    }
    // No city to walk to: there will be no bid, so the grant stays.
    return pickCity(PChar) != nullptr;
}

// Storehouse: the current purchase price, and only while stock is above AH_PLAYER_RESERVE.
// Player book: median of the last 10 sales for this stack flag. No sales: do not buy. The bid is that median,
// cut down to the phase 1 ceiling when BaseSell is positive, and never raised. The no-history vendor multiple is for listings only.
auto bidPrice(const uint16 item, const bool stack, const uint32 base, const bool fresh) -> uint32
{
    if (houseOn())
    {
        return houseBuy(item, stack, fresh);
    }
    const auto& hist = history(item, stack);
    if (!hist.known || hist.sales.empty())
    {
        return 0;
    }
    auto price = medianOf(hist.sales);
    if (base > 0)
    {
        const auto ceiling = scale(base, settingOr<uint32>("bots.AH_PRICE_CEILING_MULT", 40));
        if (ceiling > 0 && price > ceiling)
        {
            price = ceiling;
        }
    }
    if (price < 1 || price > kPriceMax)
    {
        return 0;
    }
    return price;
}

// How many open rows of this item a real player is selling. price is not selected. A failed read does not bid.
auto playerOpen(const uint16 item, const bool stack, const bool fresh) -> std::optional<uint32>
{
    auto& row = gPlayers[histKey(item, stack)];
    const auto now = timer::now();
    if (!fresh && row.known && now - row.at < kBookFor)
    {
        return row.n;
    }
    const auto rows = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT COUNT(*) AS n FROM auction_house a "
                                "LEFT JOIN bot_pool p ON p.charid = a.seller "
                                "WHERE a.itemid = ? AND a.stack = ? AND a.sale = 0 AND a.buyer_name IS NULL AND p.charid IS NULL",
                                item, stack ? 1 : 0);
    }());
    if (!rows)
    {
        row.known = false;
        return std::nullopt;
    }
    uint32 n = 0;
    FOR_DB_SINGLE_RESULT(rows)
    {
        n = rows->get<uint32>("n");
    }
    row.n     = n;
    row.at    = now;
    row.known = true;
    return n;
}

auto roomFor(CCharEntity* PChar, const uint32 price, const uint32 budgetLeft) -> bool
{
    if (price == 0 || price > budgetLeft || PChar == nullptr)
    {
        return false;
    }
    const auto gil     = gilOf(PChar);
    const auto reserve = settingOr<uint32>("bots.AH_GIL_RESERVE", 10000);
    if (gil <= reserve)
    {
        return false;
    }
    return price <= gil - reserve;
}

auto offerFor(CCharEntity* PChar, const uint16 id, const bool wantStack, const uint32 budgetLeft, const bool fresh) -> std::optional<Offer>
{
    const auto* PItem = xi::items::lookup(id);
    if (PChar == nullptr || PItem == nullptr || PItem->hasFlag(xi::ItemFlag::NoAuction) || PItem->getAHCat() == 0)
    {
        return std::nullopt;
    }
    if (PItem->hasFlag(xi::ItemFlag::Rare) && charutils::getItemCount(PChar, id) > 0)
    {
        return std::nullopt;
    }
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr || PBag->GetFreeSlotsCount() == 0)
    {
        return std::nullopt;
    }
    const bool stack = wantStack && PItem->getStackSize() > 1;
    const auto price = bidPrice(id, stack, PItem->getBasePrice(), fresh);
    if (!roomFor(PChar, price, budgetLeft))
    {
        return std::nullopt;
    }
    // Storehouse reserve is the stock check in houseBuy. This count is the player book: seller outside the pool.
    // House rows are seller 0, so they would all look like player listings and block a full shelf.
    if (!houseOn())
    {
        const auto open = playerOpen(id, stack, fresh);
        if (!open)
        {
            return std::nullopt;
        }
        const auto reserve = settingOr<uint32>("bots.AH_PLAYER_RESERVE", 1);
        // One bid buys one row, and the cheapest floor is hidden. Leave the reserve by not bidding at all.
        if (*open > 0 && *open <= reserve)
        {
            return std::nullopt;
        }
    }
    Offer offer;
    offer.item  = id;
    offer.qty   = stack ? PItem->getStackSize() : 1u;
    offer.stack = stack;
    offer.price = price;
    return offer;
}

auto matOffer(const Bot& bot, CCharEntity* PChar, const uint32 budget, const bool fresh) -> std::optional<Offer>
{
    const auto id = bot.wantedItem;
    if (id == 0 || PChar == nullptr || canFarmItem(PChar, id))
    {
        return std::nullopt;
    }
    const auto* PItem = xi::items::lookup(id);
    if (PItem == nullptr)
    {
        return std::nullopt;
    }
    // Crystals are ingredients when the craft is short one. A stack the bot already holds is not missing.
    const auto size = std::max<uint32>(PItem->getStackSize(), 1u);
    if (charutils::getItemCount(PChar, id) >= size)
    {
        return std::nullopt;
    }
    auto offer = offerFor(PChar, id, true, budget, fresh);
    if (offer)
    {
        offer->kind = BidKind::Mat;
    }
    return offer;
}

auto ammoOffer(const Bot& bot, CCharEntity* PChar, const uint32 budget, const bool fresh) -> std::optional<Offer>
{
    if (bot.ahAmmoMiss || bot.ammoId == 0 || PChar == nullptr || charutils::getItemCount(PChar, bot.ammoId) > 0)
    {
        return std::nullopt;
    }
    auto offer = offerFor(PChar, bot.ammoId, true, budget, fresh);
    if (offer)
    {
        offer->kind = BidKind::Ammo;
    }
    return offer;
}

auto gearOffer(const Bot& bot, CCharEntity* PChar, const uint32 budget, const bool fresh) -> std::optional<Offer>
{
    const auto id = nextGearBuy(PChar);
    if (id == 0 || id == bot.ahMissGear)
    {
        return std::nullopt;
    }
    auto offer = offerFor(PChar, id, false, budget, fresh);
    if (offer)
    {
        offer->kind = BidKind::Gear;
    }
    return offer;
}

void markMiss(Bot& bot, const Offer& offer)
{
    if (offer.kind == BidKind::Gear)
    {
        bot.ahMissGear = offer.item;
        askRegear(bot, "auction", offer.item);
    }
    else if (offer.kind == BidKind::Ammo)
    {
        bot.ahAmmoMiss = true;
    }
}

// Gil that left the inventory. 0 is no match: the bid is not raised and not sent again this trip.
auto placeBid(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const Offer& offer) -> uint32
{
    const auto beforeGil = gilOf(PChar);
    const auto beforeQty = charutils::getItemCount(PChar, offer.item);
    auto       packet    = makePacket<GP_CLI_COMMAND_AUC>();
    auto*      bid       = packet->as<GP_CLI_COMMAND_AUC>();
    bid->Command         = GP_CLI_COMMAND_AUC_COMMAND::Bid;
    bid->AucWorkIndex    = 0;
    bid->Result          = 0;
    bid->ResultStatus    = 0;
    bid->Param.Bid.BidPrice   = offer.price;
    bid->Param.Bid.ItemNo     = offer.item;
    bid->Param.Bid.ItemStacks = offer.stack ? 0u : 1u;
    ShowInfoFmt("bots: {} bids {} {} at {}", bot.name, offer.qty, itemLabel(offer.item), offer.price);
    send(bot, packets, *packet);

    const auto afterGil = gilOf(PChar);
    const auto afterQty = charutils::getItemCount(PChar, offer.item);
    const auto paid     = beforeGil > afterGil ? beforeGil - afterGil : 0u;
    const bool landed   = afterQty > beforeQty || paid == offer.price;
    ShowInfoFmt("bots: {} {}", bot.name, landed ? "bought" : "no match");
    if (!landed)
    {
        return 0;
    }
    ++gTally.bought;
    gTally.gilOut += paid;
    return paid != 0 ? paid : offer.price;
}

auto wantsBuy(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (!buying() || PChar == nullptr)
    {
        return false;
    }
    const auto budget = settingOr<uint32>("bots.AH_BUY_BUDGET", 50000);
    if (settingOr<bool>("bots.AH_BUY_MATS", false) && matOffer(bot, PChar, budget, false))
    {
        return true;
    }
    if (settingOr<bool>("bots.AH_BUY_AMMO", false) && ammoOffer(bot, PChar, budget, false))
    {
        return true;
    }
    return settingOr<bool>("bots.AH_BUY_GEAR", false) && gearOffer(bot, PChar, budget, false).has_value();
}

// One bid per item, in switch order. A miss does not raise the price.
// PLAYER_ITEMS off: gear and ammo then fall back to the grant. On: they do not.
void buySome(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (!buying() || PChar == nullptr)
    {
        return;
    }
    uint32 budget = settingOr<uint32>("bots.AH_BUY_BUDGET", 50000);
    std::vector<Offer> offers;
    auto add = [&](std::optional<Offer> offer)
    {
        if (!offer)
        {
            return;
        }
        for (const auto& prior : offers)
        {
            if (prior.item == offer->item && prior.stack == offer->stack)
            {
                return;
            }
        }
        offers.push_back(*offer);
    };
    if (settingOr<bool>("bots.AH_BUY_MATS", false))
    {
        add(matOffer(bot, PChar, budget, true));
    }
    if (settingOr<bool>("bots.AH_BUY_AMMO", false))
    {
        add(ammoOffer(bot, PChar, budget, true));
    }
    if (settingOr<bool>("bots.AH_BUY_GEAR", false))
    {
        add(gearOffer(bot, PChar, budget, true));
    }

    bool boughtGear = false;
    bool boughtAmmo = false;
    for (const auto& offer : offers)
    {
        auto live = offer;
        if (houseOn())
        {
            // Stock moves. Bid the price on the shelf now. Zero means the reserve is all that is left, so do not take it.
            live.price = houseBuy(offer.item, offer.stack, true);
            if (live.price == 0)
            {
                continue;
            }
        }
        if (!roomFor(PChar, live.price, budget))
        {
            markMiss(bot, offer);
            continue;
        }
        const auto spent = placeBid(bot, packets, PChar, live);
        if (spent == 0)
        {
            markMiss(bot, offer);
            if (bot.tripReason.empty())
            {
                bot.tripReason = "no match";
            }
            continue;
        }
        budget = budget > spent ? budget - spent : 0;
        if (offer.kind == BidKind::Gear)
        {
            boughtGear     = true;
            bot.ahMissGear = 0;
            bot.ahGearBy   = {};
            askRegear(bot, "auction", offer.item);
        }
        else if (offer.kind == BidKind::Ammo)
        {
            boughtAmmo     = true;
            bot.ahAmmoMiss = false;
            bot.ahAmmoBy   = {};
        }
        if (bot.tripReason.empty() || bot.tripReason == "no match")
        {
            bot.tripReason = "bought";
        }
    }

    // Still missing after this trip: the house did not supply it, so the grant stands.
    // PLAYER_ITEMS on: the miss is not a grant. The want list uses a vendor, a synth, gathering, or a drop.
    if (!playerItemsOn() && settingOr<bool>("bots.AH_BUY_GEAR", false) && !boughtGear)
    {
        if (const auto id = nextGearBuy(PChar); id != 0 && charutils::getItemCount(PChar, id) == 0)
        {
            bot.ahMissGear = id;
            askRegear(bot, "auction", id);
        }
    }
    if (!playerItemsOn() && settingOr<bool>("bots.AH_BUY_AMMO", false) && !boughtAmmo && bot.ammoId != 0 && charutils::getItemCount(PChar, bot.ammoId) == 0)
    {
        bot.ahAmmoMiss = true;
    }
}

} // namespace

// True when matOffer would bid on this stack: AH_BUY, AH_BUY_MATS, and a price the bid will pay.
// Player book: a real-player listing above the reserve. Storehouse: stock above AH_PLAYER_RESERVE.
auto matListed(CCharEntity* PChar, const uint16 itemId) -> bool
{
    if (!buying() || !settingOr<bool>("bots.AH_BUY_MATS", false) || PChar == nullptr || itemId == 0)
    {
        return false;
    }
    const auto budget = settingOr<uint32>("bots.AH_BUY_BUDGET", 50000);
    return offerFor(PChar, itemId, true, budget, false).has_value();
}

// One stack, one outlet. The auction house takes it when a completed sale or a BaseSell floor can price it
// and the bot, item, and house caps still have room. Craft and wanted reserves stay in the bag either way,
// so the purge cannot eat the crystals a synth still needs. That keep is before priced(): with the
// storehouse on, priced() is false for an item the table does not list, and the purge has no keep of its own.
// A house deposit has no listing cap, so only the next trip or two (houseSoon) is held back. The rest can
// go to a vendor or the purge. The bazaar keeps what it already lists once this returns false. A trip
// already walking is on the purge skip list too.
auto auctionProtects(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (!selling() || PChar == nullptr || blocked(PItem) || equipped(PChar, PItem))
    {
        return false;
    }
    const auto id   = PItem->getID();
    const auto base = PItem->getBasePrice();
    if (ownsCraftMaterial(bot, id) || id == bot.wantedItem || (id == bot.farmItem && bot.farmGoal > 0))
    {
        return true;
    }
    if (!priced(id, base))
    {
        return false;
    }
    if (houseOn())
    {
        // Not a deposit at all: the vendor and the purge can take it, same as a failed canPost.
        if (!canPost(bot, PChar, PItem, true, false) && !canPost(bot, PChar, PItem, false, false))
        {
            return false;
        }
        return houseSoon(bot, PChar, PItem);
    }
    return canPost(bot, PChar, PItem, true, true) || canPost(bot, PChar, PItem, false, true);
}

auto auctionHoldsReplaced(const Bot& bot, const CItem* PItem) -> bool
{
    if (!selling() || blocked(PItem))
    {
        return false;
    }
    return priced(PItem->getID(), PItem->getBasePrice());
}

auto auctionHeldGear(const Bot& bot, CCharEntity* PChar) -> uint16
{
    if (!buyEligible(bot, PChar) || !settingOr<bool>("bots.AH_BUY_GEAR", false))
    {
        return 0;
    }
    const auto offer = gearOffer(bot, PChar, settingOr<uint32>("bots.AH_BUY_BUDGET", 50000), false);
    return offer ? offer->item : static_cast<uint16>(0);
}

auto auctionHoldsAmmo(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (!buyEligible(bot, PChar) || !settingOr<bool>("bots.AH_BUY_AMMO", false))
    {
        return false;
    }
    // The ammo slot is empty. Holding it through the post-trip rest would leave nothing to fire.
    if (timer::now() < bot.ahRest)
    {
        return false;
    }
    return ammoOffer(bot, PChar, settingOr<uint32>("bots.AH_BUY_BUDGET", 50000), false).has_value();
}

void auctionGrantLate(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    // A late bid is not turned into a grant while bots get items the way players do.
    if (playerItemsOn())
    {
        if (!buying() || PChar == nullptr)
        {
            bot.ahGearBy = {};
            bot.ahAmmoBy = {};
            return;
        }
        if (bot.ahMissGear != 0 && charutils::getItemCount(PChar, bot.ahMissGear) > 0)
        {
            bot.ahMissGear = 0;
            bot.ahGearBy   = {};
        }
        else if (bot.ahGearBy != timer::time_point{} && tick >= bot.ahGearBy)
        {
            bot.ahGearBy = {};
        }
        if (bot.ammoId != 0 && charutils::getItemCount(PChar, bot.ammoId) > 0)
        {
            bot.ahAmmoMiss = false;
            bot.ahAmmoBy   = {};
        }
        else if (bot.ahAmmoBy != timer::time_point{} && tick >= bot.ahAmmoBy)
        {
            bot.ahAmmoBy = {};
        }
        return;
    }
    if (!buying() || PChar == nullptr)
    {
        bot.ahGearBy = {};
        bot.ahAmmoBy = {};
        return;
    }
    // A walk that is already going to bid settles the grant itself. Expiring here would add the item on the way.
    const bool onTrip = bot.activity == Activity::Auction;
    if (bot.ahMissGear != 0 && charutils::getItemCount(PChar, bot.ahMissGear) > 0)
    {
        bot.ahMissGear = 0;
        bot.ahGearBy   = {};
    }
    else if (!onTrip && bot.ahGearBy != timer::time_point{} && tick >= bot.ahGearBy && bot.ahMissGear == 0)
    {
        if (const auto id = nextGearBuy(PChar); id != 0 && charutils::getItemCount(PChar, id) == 0)
        {
            bot.ahMissGear = id;
            askRegear(bot, "auction", id);
        }
        bot.ahGearBy = {};
    }
    if (bot.ammoId != 0 && charutils::getItemCount(PChar, bot.ammoId) > 0)
    {
        bot.ahAmmoMiss = false;
        bot.ahAmmoBy   = {};
    }
    else if (!onTrip && bot.ahAmmoBy != timer::time_point{} && tick >= bot.ahAmmoBy)
    {
        bot.ahAmmoMiss = true;
        bot.ahAmmoBy   = {};
    }
}

auto auctionBusy(const Bot& bot) -> bool
{
    return bot.activity == Activity::Auction;
}

auto auctionTripOpen() -> bool
{
    const auto now = timer::now();
    const auto cap = settingOr<uint32>("bots.AH_TRIPS_PER_MINUTE", 4);
    while (!gStarts.empty() && now - gStarts.front() >= std::chrono::minutes(1))
    {
        gStarts.pop_front();
    }
    return gStarts.size() < cap;
}

// False when a deposit is paid by the storehouse. The trip does not need gil up front.
auto auctionChargesFee() -> bool
{
    return !houseOn();
}

auto startAuction(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!settingOr<bool>("bots.AH_ENABLED", false) || PChar == nullptr || PChar->isDead() || bot.citizen || PChar->PParty != nullptr ||
        PChar->loc.zone == nullptr || bot.fishing || bot.crafting || bot.gather || bot.shop || bot.bazaar || tick < bot.ahRest || !auctionTripOpen())
    {
        return false;
    }
    const auto* city  = pickCity(PChar);
    const bool  box   = deliveryWaiting(bot.charId);
    const bool  goods = hasSurplus(bot, PChar);
    const bool  buy   = wantsBuy(bot, PChar);
    if (city == nullptr)
    {
        if (box || goods || buy)
        {
            noteFail(bot, "zone", true);
        }
        return false;
    }
    if (!box && !goods && !buy)
    {
        return false;
    }

    gStarts.push_back(tick);
    ++gTally.trips;
    bot.ahZoneNoted = false;
    AuctionTrip trip;
    trip.zone    = static_cast<xi::ZoneId>(city->zone);
    trip.counter = counterPos(*city);
    bot.auction  = trip;
    bot.activitySpot = Place{ trip.zone, trip.counter };
    bot.activity     = Activity::Auction;
    bot.activityUntil = tick + kTripCap;
    bot.tripReason.clear();
    const char* why = goods ? "surplus" : (box ? "delivery" : "buy");
    ShowInfoFmt("bots: {} takes up auction ({}) at {}", bot.name, why, city->name);
    return true;
}

auto onAuctionTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!bot.auction || PChar == nullptr)
    {
        bot.tripReason = "done";
        return false;
    }
    if (!settingOr<bool>("bots.AH_ENABLED", false))
    {
        bot.tripReason = "turned off";
        return false;
    }
    if (PChar->isDead())
    {
        bot.tripReason = "died";
        return false;
    }
    if (tick >= bot.activityUntil)
    {
        bot.tripReason = "time";
        return false;
    }
    if (PChar->status == xi::Status::Disappear || PChar->requestedZoneChange)
    {
        return true;
    }

    auto& trip = *bot.auction;
    if (PChar->getZone() != trip.zone)
    {
        // Already handed to the other map, or the zone change is queued. travel() again would only repeat it.
        if (PChar->loc.destination == trip.zone)
        {
            return true;
        }
        const auto* city = cityOf(static_cast<uint16>(trip.zone));
        if (city == nullptr || !reachable(*city))
        {
            noteFail(bot, "zone", true);
            bot.tripReason = "zone";
            return false;
        }
        if (moveFreeOn())
        {
            const auto step = routeFree(PChar, trip.zone, trip.counter, "auction", tick, &bot, &packets);
            if (step == RouteMove::Failed)
            {
                noteFail(bot, "zone", true);
                bot.tripReason = "zone";
                return false;
            }
            if (step != RouteMove::Arrived)
            {
                return true;
            }
        }
        else
        {
            travel(PChar, trip.zone, trip.counter, "auction");
            return true;
        }
    }

    auto at = trip.counter;
    if (auto* PNpc = findCounter(PChar); PNpc != nullptr)
    {
        at = PNpc->loc.p;
    }
    if (distance(PChar->loc.p, at) > kCounterNear)
    {
        if (bot.sitting)
        {
            setSitting(bot, packets, false);
            return true;
        }
        walkTo(PChar, at, kCounterNear, tick, "the auction house", &bot, &packets);
        return true;
    }
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr && PChar->PAI->PathFind->IsFollowingPath())
    {
        PChar->PAI->PathFind->Clear();
    }
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
        return true;
    }
    if (PChar->isInEvent())
    {
        return true;
    }
    if (PChar->loc.zone == nullptr || !PChar->loc.zone->CanUseMisc(xi::ZoneMisc::AuctionHouse))
    {
        noteFail(bot, "zone", true);
        bot.tripReason = "zone";
        return false;
    }

    // A storehouse deposit pays into inventory. Open the delivery box only when something is already waiting.
    bool blockedBox = false;
    if (!houseOn() || deliveryWaiting(bot.charId))
    {
        blockedBox = emptyBox(bot, packets, PChar);
    }
    if (!blockedBox && bot.tripReason != "zone" && selling())
    {
        listOne(bot, packets, PChar);
    }
    if (!blockedBox && bot.tripReason != "zone")
    {
        buySome(bot, packets, PChar);
    }
    if (bot.tripReason.empty())
    {
        bot.tripReason = "done";
    }
    return false;
}

// Close the delivery box or the auction container and drop the trip.
// An auction activity is left for stopActivity, which logs and clears it.
void stopAuctionTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const char* reason)
{
    if (PChar != nullptr && PChar->UContainer != nullptr)
    {
        const auto kind = PChar->UContainer->GetType();
        if (kind == UCONTAINER_RECV_DELIVERYBOX || kind == UCONTAINER_SEND_DELIVERYBOX)
        {
            sendPbx(bot, packets, static_cast<uint8>(GP_CLI_COMMAND_PBX_COMMAND::PostClose), -1, -1, -1, -1);
        }
        else if (kind == UCONTAINER_AUCTION)
        {
            PChar->UContainer->Clean();
        }
    }
    if (!bot.auction || bot.activity == Activity::Auction)
    {
        return;
    }
    ShowInfoFmt("bots: {} stops auction: {}", bot.name, reason != nullptr ? reason : "stopped");
    bot.auction.reset();
}

void auctionCensus(const timer::time_point tick)
{
    // Off, the book is empty and the line is all zeros: skip the JOIN.
    if (!settingOr<bool>("bots.AH_ENABLED", false))
    {
        return;
    }
    static timer::time_point next{};
    const auto minutes = settingOr<uint32>("bots.AH_CENSUS_MINUTES", 10);
    const auto period  = std::chrono::minutes(minutes == 0 ? 10u : minutes);
    if (next == timer::time_point{})
    {
        next = tick + period;
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + period;
    const auto& book = openBook(true);
    ShowInfoFmt("bots: ah: trips {}, listed {}, bought {}, gil out {}, gil in {}, fees {}, failed {}, open {}, players online {}", gTally.trips,
                gTally.listed, gTally.bought, gTally.gilOut, gTally.gilIn, gTally.fees, gTally.failed, book.ok ? book.total : 0, countRealPlayers());
}

} // namespace bots
