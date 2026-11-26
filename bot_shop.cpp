//
// Buying supplies and selling loot at NPC shops.
//
//   The bot walks up and sends the same packets a client does: talk, then shop buy
//   (0x083) or guild buy (0x0AA), or sell appraise (0x084) and sell confirm (0x085).
//   Nothing is added or removed except by those handlers. Which NPC stocks an item
//   is the generated table (tools/build_shops.py), indexed once at startup.
//

#include "bots.h"

#include "bot_shops_data.h"

#include "common/logging.h"
#include "common/utils.h"
#include "common/vana_time.h"
#include "common/xirand.h"

#include "data/enums/item_flag.h"
#include "data/enums/skill_type.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/enums/chat_message_type.h"
#include "map/items.h"
#include "map/items/item.h"
#include "map/items/item_weapon.h"
#include "map/packet_system.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/c2s/0x05b_eventend.h"
#include "map/packets/c2s/0x083_shop_buy.h"
#include "map/packets/c2s/0x084_shop_sell_req.h"
#include "map/packets/c2s/0x085_shop_sell_set.h"
#include "map/packets/c2s/0x0aa_guild_buy.h"
#include "map/trade_container.h"
#include "map/utils/itemutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace bots
{

namespace
{

constexpr float  kShopNear   = 5.5f; // talk is accepted out to 6
constexpr int    kBagRoom    = 5;    // Z1 calls the bag nearly full under this many free slots
constexpr auto   kShopCap    = std::chrono::minutes(20);
constexpr uint16 kWillowRod  = 17391;
constexpr uint16 kLugworm    = 17395;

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
    auto* PBag = PChar != nullptr ? PChar->getStorage(LOC_INVENTORY) : nullptr;
    const auto* PGil = PBag != nullptr ? PBag->GetItem(0) : nullptr;
    return PGil != nullptr ? PGil->getQuantity() : 0;
}

auto budgetOf(CCharEntity* PChar) -> uint32
{
    const auto gil     = gilOf(PChar);
    const auto share   = settingOr<uint32>("bots.SHOP_GIL_SHARE", 30);
    const auto reserve = settingOr<uint32>("bots.SHOP_GIL_RESERVE", 1000);
    if (gil <= reserve)
    {
        return 0;
    }
    const auto slice = static_cast<uint32>((static_cast<uint64>(gil) * std::min<uint32>(share, 100)) / 100);
    return std::min(slice, gil - reserve);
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
    const auto nation = static_cast<uint8>(PChar->profile.nation);
    const bool home   = (nation == 0 && vendor.zone >= 230 && vendor.zone <= 233) ||
                      (nation == 1 && vendor.zone >= 234 && vendor.zone <= 237) ||
                      (nation == 2 && vendor.zone >= 238 && vendor.zone <= 242);
    if (home)
    {
        score -= 20000;
    }
    return score;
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
    return nullptr;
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
    auto* PBag = PChar->getStorage(LOC_INVENTORY);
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
            if (!openNow(vendor) || !rankOk(PChar, offer) || offer.price >= price)
            {
                continue;
            }
            best  = item;
            price = offer.price;
        }
    }
    return best;
}

void noteNoGil(Bot& bot)
{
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

void endEvent(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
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

// Medicines, ninja tools, and automaton oil. The restock puts these back by id; selling them would just buy the same trip again.
// Rods, bait, and fish are tradeKept. Rare, Ex, and NoSale never go to a vendor.
auto keepItem(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool
{
    const auto id = PItem->getID();
    if (id == kEchoDrops || id == kSilentOil || id == kPrismPowder || id == 18731 || id == static_cast<uint16>(ITEMID::SHIHEI))
    {
        return true;
    }
    if (tradeKept(id) || ownsCraftMaterial(bot, id) || id == bot.wantedItem || id == bot.farmItem)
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
    auto* PBag = PChar->getStorage(LOC_INVENTORY);
    return PBag != nullptr ? static_cast<int>(PBag->GetFreeSlotsCount()) : -1;
}

void beginTrip(Bot& bot, CCharEntity* PChar, const uint16 vendorIndex, const bool selling, const timer::time_point tick)
{
    const auto& vendor = shops::kVendors[vendorIndex];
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
    trip.until = tick + kShopCap;
    bot.shop   = std::move(trip);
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

auto buyOne(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    auto& trip = *bot.shop;
    if (trip.guild && !openNow(shops::kVendors[trip.vendor]))
    {
        ShowInfoFmt("bots: {} skips shopping: {} is closed", bot.name, prettyName(trip.npcName));
        bot.shop.reset();
        return false;
    }
    if (trip.next >= trip.count)
    {
        if (trip.spent == 0)
        {
            ShowInfoFmt("bots: {} skips shopping: {} is not stocking it", bot.name, prettyName(trip.npcName));
        }
        bot.shop.reset();
        return false;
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

    if (trip.guild)
    {
        if (PChar->guildShopNpc_.UniqueNo == 0)
        {
            ShowInfoFmt("bots: {} skips shopping: {} did not open", bot.name, prettyName(trip.npcName));
            bot.shop.reset();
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
            bot.shop.reset();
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
            ++trip.next;
            return true;
        }
        const auto price = PChar->Container->getQuantity(static_cast<uint8>(slot));
        const auto left  = trip.budget > trip.spent ? trip.budget - trip.spent : 0;
        if (price == 0 || price > left)
        {
            ++trip.next;
            return true;
        }
        qty = std::min<uint16>(qty, static_cast<uint16>(left / price));
        if (qty == 0)
        {
            ++trip.next;
            return true;
        }
        auto  packet        = makePacket<GP_CLI_COMMAND_SHOP_BUY>();
        auto* buy           = packet->as<GP_CLI_COMMAND_SHOP_BUY>();
        buy->ItemNum           = qty;
        buy->ShopItemIndex     = static_cast<uint16>(slot);
        buy->PropertyItemIndex = 0;
        send(bot, packets, *packet);
    }

    const auto after = gilOf(PChar);
    if (after < before)
    {
        const auto cost = before - after;
        trip.spent += cost;
        ShowInfoFmt("bots: {} buys {} {} from {} at {} for {}g", bot.name, qty, itemLabel(line.item), prettyName(trip.npcName),
                    zoneLabel(PChar->getZone()), cost);
    }
    ++trip.next;
    if (trip.next >= trip.count)
    {
        bot.shop.reset();
        return false;
    }
    return true;
}

auto sellOne(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    auto& trip = *bot.shop;
    if (freeRoom(PChar) >= kBagRoom)
    {
        if (trip.sold > 0)
        {
            ShowInfoFmt("bots: {} sells {} items to {} for {}g", bot.name, trip.sold, prettyName(trip.npcName), trip.earned);
        }
        bot.shop.reset();
        return false;
    }
    if (PChar->Container == nullptr || PChar->Container->getExSize() == 0)
    {
        ShowInfoFmt("bots: {} skips shopping: {} did not open", bot.name, prettyName(trip.npcName));
        bot.shopNoSell = true;
        bot.shop.reset();
        return false;
    }

    auto* PBag = PChar->getStorage(LOC_INVENTORY);
    if (PBag == nullptr)
    {
        bot.shop.reset();
        return false;
    }
    uint8       slot = 0;
    const CItem* PSell = nullptr;
    for (uint8 at = trip.sellFrom; at <= PBag->GetSize(); ++at)
    {
        const auto* PItem = PBag->GetItem(at);
        if (PItem == nullptr || keepItem(bot, PChar, PItem))
        {
            continue;
        }
        slot  = at;
        PSell = PItem;
        break;
    }
    if (PSell == nullptr)
    {
        if (trip.sold > 0)
        {
            ShowInfoFmt("bots: {} sells {} items to {} for {}g", bot.name, trip.sold, prettyName(trip.npcName), trip.earned);
        }
        else
        {
            ShowInfoFmt("bots: {} skips shopping: nothing to sell", bot.name);
        }
        if (freeRoom(PChar) < kBagRoom)
        {
            bot.shopNoSell = true;
        }
        bot.shop.reset();
        return false;
    }

    const auto before = gilOf(PChar);
    const auto qty    = static_cast<uint32>(PSell->getQuantity());
    const auto id     = PSell->getID();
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
    if (after > before)
    {
        trip.earned += after - before;
        trip.sold = static_cast<uint16>(std::min<uint32>(static_cast<uint32>(trip.sold) + qty, 65535));
    }
    else
    {
        trip.sellFrom = static_cast<uint8>(slot + 1);
    }
    return true;
}

} // namespace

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

auto shopForSupplies(Bot& bot, CCharEntity* PChar, const std::vector<ShopBuy>& wants, uint16& unsold) -> bool
{
    unsold = 0;
    if (!shoppingOn() || PChar == nullptr || wants.empty() || bot.shop)
    {
        return false;
    }

    const auto budget = budgetOf(PChar);
    if (budget == 0)
    {
        noteNoGil(bot);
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
            ++here;
            sum += offer->price;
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

    if (best < 0)
    {
        if (anyClosed && nobody.empty())
        {
            const auto& shut = shops::kVendors[closedAt >= 0 ? closedAt : 0];
            ShowInfoFmt("bots: {} skips shopping: {} is closed", bot.name, prettyName(shut.name));
        }
        else
        {
            const auto id = unsold != 0 ? unsold : wants.front().item;
            ShowInfoFmt("bots: {} skips shopping: no vendor for {}", bot.name, itemLabel(id));
        }
        return false;
    }

    beginTrip(bot, PChar, static_cast<uint16>(best), false, timer::now());
    auto&       trip = *bot.shop;
    const auto& row  = shops::kVendors[best];
    uint32      left = budget;
    for (const auto& want : wants)
    {
        if (trip.count >= std::size(trip.line))
        {
            break;
        }
        const auto* offer = offerOn(row, want.item);
        if (offer == nullptr || !rankOk(PChar, *offer) || offer->price == 0 || offer->price > left)
        {
            continue;
        }
        const auto* PItem = xi::items::lookup(want.item);
        auto        qty   = want.qty;
        if (PItem != nullptr)
        {
            qty = std::min<uint16>(qty, static_cast<uint16>(std::min<uint32>(PItem->getStackSize(), 99)));
        }
        const auto affordable = static_cast<uint16>(left / offer->price);
        qty                    = std::min(qty, affordable);
        if (qty == 0)
        {
            continue;
        }
        trip.line[trip.count++] = ShopBuy{ want.item, qty };
        left -= static_cast<uint32>(static_cast<uint64>(offer->price) * qty);
    }
    if (trip.count == 0)
    {
        bot.shop.reset();
        noteNoGil(bot);
        return false;
    }
    ShowInfoFmt("bots: {} goes shopping at {} in {}", bot.name, prettyName(trip.npcName), zoneLabel(trip.zone));
    return true;
}

auto shopForFishing(Bot& bot, CCharEntity* PChar) -> bool
{
    if (!shoppingOn() || PChar == nullptr || bot.shop)
    {
        return false;
    }
    std::vector<ShopBuy> wants;
    if (!holdingFishing(PChar, true))
    {
        auto rod = cheapestFishing(PChar, true);
        if (rod == 0 && fishingPiece(kWillowRod, PChar->GetMLevel(), true))
        {
            rod = kWillowRod;
        }
        if (rod != 0)
        {
            wants.push_back(ShopBuy{ rod, 1 });
        }
    }
    if (!holdingFishing(PChar, false))
    {
        auto bait = cheapestFishing(PChar, false);
        if (bait == 0 && fishingPiece(kLugworm, PChar->GetMLevel(), false))
        {
            bait = kLugworm;
        }
        if (bait != 0)
        {
            wants.push_back(ShopBuy{ bait, xirand::GetRandomNumber<uint16>(12, 25) });
        }
    }
    if (wants.empty())
    {
        return false;
    }
    uint16 unsold = 0;
    return shopForSupplies(bot, PChar, wants, unsold);
}

auto onShopTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!bot.shop)
    {
        return false;
    }
    if (PChar == nullptr || PChar->PParty != nullptr || bot.citizen || PChar->isDead())
    {
        const char* why = "stopped";
        if (PChar != nullptr && PChar->PParty != nullptr)
        {
            why = "joined a party";
        }
        else if (PChar != nullptr && PChar->isDead())
        {
            why = "died";
        }
        ShowInfoFmt("bots: {} stops shopping: {}", bot.name, why);
        bot.shop.reset();
        return false;
    }
    if (tick >= bot.shop->until)
    {
        ShowInfoFmt("bots: {} stops shopping: too long", bot.name);
        bot.shop.reset();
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
            travel(PChar, trip.zone, trip.spot);
        }
        return true;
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
    const auto at = PNpc != nullptr ? PNpc->loc.p : trip.spot;
    if (distance(PChar->loc.p, at) > kShopNear)
    {
        walkTo(PChar, at, 4.0f, tick);
        return true;
    }
    if (PNpc == nullptr)
    {
        ShowInfoFmt("bots: {} skips shopping: no vendor", bot.name);
        bot.shop.reset();
        return false;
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
        endEvent(bot, packets, PChar);
        return true;
    }
    if (!trip.opened)
    {
        // Talk is what fills the shop container (or opens the guild). Buy on the next tick, once that has run.
        sendTalk(bot, packets, PNpc);
        trip.opened = true;
        trip.phase  = 1;
        if (PChar->isInEvent())
        {
            endEvent(bot, packets, PChar);
        }
        return true;
    }
    if (trip.selling)
    {
        return sellOne(bot, packets, PChar);
    }
    return buyOne(bot, packets, PChar);
}

auto shopSellIfNeeded(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!shoppingOn() || PChar == nullptr || bot.shop || bot.citizen || PChar->PParty != nullptr || bot.fishing || bot.crafting || bot.gather)
    {
        return false;
    }
    const auto room = freeRoom(PChar);
    if (room < 0)
    {
        return false;
    }
    if (room >= kBagRoom)
    {
        bot.shopNoSell = false;
        return false;
    }
    if (bot.shopNoSell || PChar->PAI == nullptr || PChar->PAI->IsEngaged() || PChar->isDead())
    {
        return false;
    }

    int  best  = -1;
    int  score = 0;
    for (uint16 vendor = 0; vendor < std::size(shops::kVendors); ++vendor)
    {
        const auto& row = shops::kVendors[vendor];
        if (row.guild != 0 || row.count == 0)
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
    beginTrip(bot, PChar, static_cast<uint16>(best), true, tick);
    ShowInfoFmt("bots: {} goes shopping at {} in {}", bot.name, prettyName(bot.shop->npcName), zoneLabel(bot.shop->zone));
    return true;
}

auto shopHoldsLoot(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (!shoppingOn() || PChar == nullptr || PChar->loc.zone == nullptr || bot.citizen || PChar->PParty != nullptr)
    {
        return false;
    }
    if (bot.shop)
    {
        return true;
    }
    if (bot.shopNoSell || bot.fishing || bot.crafting || bot.gather)
    {
        return false;
    }
    const auto room = freeRoom(PChar);
    return room >= 0 && room < kBagRoom;
}

} // namespace bots
