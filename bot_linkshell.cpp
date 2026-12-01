//
// The bots' linkshells. LINKSHELL (Wanderers): every other pool character wears its pearl, and a
// player who asks one of them for a pearl by tell gets one of their own. KEY_LINKSHELL (Keystone):
// every key bot wears that pearl, in slot 2 when Wanderers is already in slot 1, and a player who
// asks a key bot gets a Keystone pearl the same way. JP_LINKSHELL (Yamato): every JP bot wears that
// pearl the same way, and a real player who asks in Japanese gets one.
//

#include "bots.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/settings.h"

#include "map/entities/char_entity.h"
#include "map/enums/chat_message_type.h"
#include "map/item_container.h"
#include "map/items.h"
#include "map/items/item_equipment.h"
#include "map/items/item_linkshell.h"
#include "map/linkshell.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace bots
{

namespace
{

constexpr uint16 kColor    = 0xF5A3; // Wanderers

uint32 shellId      = 0;
uint32 keyShellId   = 0;
uint32 jpShellId    = 0;
uint32 windyShellId = 0;
uint32 haremShellId = 0;
uint32 sageShellId  = 0; // PLAYER_LS_NAME, while SAGE_BOTS is on. Real players get it from the server module

constexpr uint16 kSageColor = 0xF0F8; // only used if the shell has to be made here; the one-time SQL sets its own

// Every other pool character, so the same ones carry Wanderers from one start to the next.
auto member(const uint32 charId) -> bool
{
    return charId % 2 == 0;
}

auto lettersOnly(const std::string& name) -> bool
{
    return !name.empty() && std::ranges::all_of(name, [](const char c) { return std::isalpha(static_cast<unsigned char>(c)); });
}

auto openShell(const std::string& name, const uint16 color) -> uint32
{
    // Letters only, as the game allows; the name also goes into a Lua script as it is.
    if (!lettersOnly(name))
    {
        if (!name.empty())
        {
            ShowWarningFmt("bots: linkshell name {} isn't letters only; no linkshell", name);
        }
        return 0;
    }

    if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT linkshellid FROM linkshells WHERE name = ? AND broken = 0", name);
    }()); rset && rset->next())
    {
        return rset->get<uint32>("linkshellid");
    }
    return linkshell::RegisterNewLinkshell(name, color);
}

auto wearingId(const CCharEntity* PChar, const uint32 id) -> bool
{
    return id != 0 && ((PChar->PLinkshell1 != nullptr && PChar->PLinkshell1->getID() == id) ||
                       (PChar->PLinkshell2 != nullptr && PChar->PLinkshell2->getID() == id));
}

// A pearl of this linkshell in the inventory.
auto findPearl(CCharEntity* PChar, const uint32 id) -> CItemLinkshell*
{
    auto* PInventory = PChar->getStorage(xi::Container::Inventory);
    for (uint8 slot = 0; slot <= PInventory->GetSize(); ++slot)
    {
        if (auto* PPearl = dynamic_cast<CItemLinkshell*>(PInventory->GetItem(slot)); PPearl != nullptr && PPearl->GetLSID() == id)
        {
            return PPearl;
        }
    }
    return nullptr;
}

auto equipPearl(CCharEntity* PChar, CItemLinkshell* PPearl, const uint8 lsNum) -> bool
{
    if (PPearl == nullptr)
    {
        return false;
    }
    // AddOnlineMember always returns false. Membership (and PLinkshell) is the side effect.
    linkshell::AddOnlineMember(PChar, PPearl, lsNum);
    const auto slot = lsNum == 2 ? SLOT_LINK2 : SLOT_LINK1;
    if (PChar->bindEquip(slot, PPearl))
    {
        charutils::SaveCharEquip(PChar);
        syncSessionLinkshells(PChar, false);
        return true;
    }
    linkshell::DelOnlineMember(PChar, PPearl);
    syncSessionLinkshells(PChar, false);
    return false;
}

// addLinkpearl needs one free inventory slot. Equipment and pearls stay. One other stack is dropped.
auto ensureRoom(CCharEntity* PChar, sol::state& lua) -> bool
{
    auto* PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (PBag == nullptr)
    {
        return false;
    }
    if (PBag->GetFreeSlotsCount() > 0)
    {
        return true;
    }
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (PItem == nullptr || PItem->isBusy() || PItem->getCharPrice() != 0 || PItem->isType(ITEM_EQUIPMENT) || PItem->isType(ITEM_WEAPON) ||
            PItem->isType(ITEM_LINKSHELL) || PItem->getQuantity() == 0)
        {
            continue;
        }
        bool worn = false;
        for (uint8 eq = 0; eq < EquipSlotCount; ++eq)
        {
            if (static_cast<const CItem*>(PChar->getEquip(static_cast<SLOTTYPE>(eq))) == PItem)
            {
                worn = true;
            }
        }
        if (worn)
        {
            continue;
        }
        // The slot that was checked, not the first stack of this id. A shorter earlier stack makes delItem keep the item.
        const auto script = fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:delItemAt({}, {}, 0, {}) end end\n", PChar->id, PItem->getID(),
                                        PItem->getQuantity(), slot);
        if (const auto result = lua.safe_script(script, sol::script_pass_on_error); !result.valid())
        {
            const sol::error err = result;
            ShowErrorFmt("bots: linkpearl room for {} failed: {}", PChar->getName(), err.what());
            return false;
        }
        return PBag->GetFreeSlotsCount() > 0;
    }
    return false;
}

auto realMembers(const uint32 id) -> std::vector<std::string>
{
    std::vector<std::string> names;
    if (auto* PShell = id != 0 ? linkshell::GetLinkshell(id) : nullptr)
    {
        for (const auto* PMember : PShell->members)
        {
            if (!isPoolChar(PMember->id))
            {
                names.push_back(PMember->getName());
            }
        }
    }
    return names;
}

// Last ids written to accounts_sessions. A later bind skips the UPDATE when these still match.
struct SessionShell
{
    uint32 id1 = 0;
    uint32 id2 = 0;
    uint8  rank1 = 0;
    uint8  rank2 = 0;
    bool   known = false;
    bool   announced = false;
};

std::unordered_map<uint32, SessionShell> sessionShells;

// 513 linkshell, 514 pearlsack, 515 linkpearl: LSTYPE 1, 2, 3. Anything else worn there is rank 3.
auto sessionRank(CCharEntity* PChar, const uint8 slot) -> uint8
{
    const auto* PItem = PChar->getEquip(static_cast<SLOTTYPE>(slot));
    const auto  id    = PItem != nullptr ? PItem->getID() : 0;
    return id >= 513 && id <= 515 ? static_cast<uint8>(id - 512) : 3;
}

// The item is in the slot but PLinkshell was never set: AddMember returns without
// writing when this character is already in that shell's online list.
void alignLinkshellSlot(CCharEntity* PChar, const uint8 lsNum)
{
    const auto slot = lsNum == 2 ? SLOT_LINK2 : SLOT_LINK1;
    auto*      item = dynamic_cast<CItemLinkshell*>(PChar->getEquip(slot));
    if (item == nullptr)
    {
        return;
    }
    auto* bound = lsNum == 2 ? PChar->PLinkshell2 : PChar->PLinkshell1;
    // A slot bound to a different shell is left alone: rebinding it here would leave the bot
    // in that shell's member list with no pointer to clear it, and a later DelOnlineMember
    // could free a shell the other slot still points at.
    if (bound != nullptr)
    {
        return;
    }
    linkshell::AddOnlineMember(PChar, item, lsNum);
    bound = lsNum == 2 ? PChar->PLinkshell2 : PChar->PLinkshell1;
    if (bound != nullptr)
    {
        return;
    }
    // AddMember returned early: the bot is already in that shell's list. Point this slot at it
    // only when the other slot does not, so DelMember's if / else-if clears exactly one slot.
    auto* other = lsNum == 2 ? PChar->PLinkshell1 : PChar->PLinkshell2;
    if (auto* shell = linkshell::GetLinkshell(item->GetLSID()); shell != nullptr && shell != other)
    {
        if (lsNum == 2)
        {
            PChar->PLinkshell2 = shell;
        }
        else
        {
            PChar->PLinkshell1 = shell;
        }
    }
}

} // namespace

void syncSessionLinkshells(CCharEntity* PChar, const bool force)
{
    if (PChar == nullptr || !isPoolChar(PChar->id))
    {
        return;
    }
    alignLinkshellSlot(PChar, 1);
    alignLinkshellSlot(PChar, 2);

    const uint32 ls1 = PChar->PLinkshell1 != nullptr ? PChar->PLinkshell1->getID() : 0;
    const uint32 ls2 = PChar->PLinkshell2 != nullptr ? PChar->PLinkshell2->getID() : 0;
    const uint8  r1  = ls1 != 0 ? sessionRank(PChar, SLOT_LINK1) : 0;
    const uint8  r2  = ls2 != 0 ? sessionRank(PChar, SLOT_LINK2) : 0;

    auto& prev = sessionShells[PChar->id];
    // One line per bot, the first time the ids are seen after enterZone's write.
    if (!force && !prev.announced && (ls1 != 0 || ls2 != 0))
    {
        ShowInfoFmt("bots: {} linkshell session {}/{}", PChar->getName(), ls1, ls2);
        prev.announced = true;
    }
    const bool same = prev.known && prev.id1 == ls1 && prev.rank1 == r1 && prev.id2 == ls2 && prev.rank2 == r2;
    if (!force && same)
    {
        return;
    }
    // No pearl and nothing written yet: the session row is already 0. enterZone still
    // writes, because the previous character's destructor just cleared the columns,
    // and an arrival can keep a row that has the previous ids.
    if (!force && !prev.known && ls1 == 0 && ls2 == 0)
    {
        prev.known = true;
        return;
    }
    {
        BotDbTimer t;
        db::preparedStmt("UPDATE accounts_sessions SET linkshellid1 = ?, linkshellrank1 = ?, linkshellid2 = ?, linkshellrank2 = ? WHERE charid = ?",
                         ls1, r1, ls2, r2, PChar->id);
    }
    prev.id1       = ls1;
    prev.rank1     = r1;
    prev.id2       = ls2;
    prev.rank2     = r2;
    prev.known     = true;
}

void ensureLinkshell()
{
    const auto wanderers = settings::get<std::string>("bots.LINKSHELL");
    shellId              = openShell(wanderers, kColor);
    if (lettersOnly(wanderers))
    {
        ShowInfoFmt("bots: linkshell {} is {}", wanderers, shellId != 0 ? fmt::format("id {}", shellId) : std::string("unavailable"));
    }

    // A cohort shell only exists while that group is on. Off, this start does not create it or hand pearls out.
    keyShellId   = 0;
    jpShellId    = 0;
    windyShellId = 0;
    haremShellId = 0;
    sageShellId  = 0;
    if (sageBotsOn())
    {
        const auto name = playerLsName();
        sageShellId     = openShell(name, kSageColor);
        if (lettersOnly(name))
        {
            ShowInfoFmt("bots: linkshell {} is {}", name, sageShellId != 0 ? fmt::format("id {}", sageShellId) : std::string("unavailable"));
        }
    }
    for (const auto& row : cohortRows())
    {
        if (!row.on)
        {
            continue;
        }
        const auto id = openShell(row.shell, row.color);
        if (row.id == 1)
        {
            keyShellId = id;
        }
        else if (row.id == 2)
        {
            jpShellId = id;
        }
        else if (row.id == 3)
        {
            windyShellId = id;
        }
        else if (row.id == 4)
        {
            haremShellId = id;
        }
        if (lettersOnly(row.shell))
        {
            ShowInfoFmt("bots: linkshell {} is {}", row.shell, id != 0 ? fmt::format("id {}", id) : std::string("unavailable"));
        }
    }
}

auto offersPearls(const Bot& bot) -> bool
{
    const auto* PChar = bot.entity();
    return PChar != nullptr && wearingId(PChar, shellId);
}

auto offersKeystone(const Bot& bot) -> bool
{
    const auto* PChar = bot.entity();
    return keyBotsOn() && bot.keyBot && PChar != nullptr && wearingId(PChar, keyShellId);
}

auto offersYamato(const Bot& bot) -> bool
{
    const auto* PChar = bot.entity();
    return jpBotsOn() && bot.jpBot && PChar != nullptr && wearingId(PChar, jpShellId);
}

auto offersFamiglia(const Bot& bot) -> bool
{
    const auto* PChar = bot.entity();
    return windyBotsOn() && bot.windyBot && PChar != nullptr && wearingId(PChar, windyShellId);
}

auto offersHarem(const Bot& bot) -> bool
{
    const auto* PChar = bot.entity();
    return haremOn() && bot.haremBot && PChar != nullptr && wearingId(PChar, haremShellId);
}

auto wearsKeystone(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && wearingId(PChar, keyShellId);
}

auto wearsYamato(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && wearingId(PChar, jpShellId);
}

auto wearsFamiglia(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && wearingId(PChar, windyShellId);
}

auto wearsHarem(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && wearingId(PChar, haremShellId);
}

auto wearsCohortShell(const CCharEntity* PChar, const uint8 cohort) -> bool
{
    switch (cohort)
    {
        case 1:
            return wearsKeystone(PChar);
        case 2:
            return wearsYamato(PChar);
        case 3:
            return wearsFamiglia(PChar);
        case 4:
            return wearsHarem(PChar);
        default:
            return false;
    }
}

// The leader of each endgame shell (Keystone, Yamato, Famiglia, the Harem) also wears the players' shell,
// so players can reach the groups. The highest-level member of the roster, then the oldest character,
// so the pick does not move with who is online. Only while SAGE_BOTS has the players' shell open.
std::set<uint32> gShellLeaders;
std::array<std::string, 5> gShellLeaderNames;

void noteShellLeaders(const std::vector<PoolEntry>& pool)
{
    gShellLeaders.clear();
    gShellLeaderNames = {};
    if (!sageBotsOn())
    {
        return;
    }
    std::array<const PoolEntry*, 5> best{};
    for (const auto& entry : pool)
    {
        const uint8 group = entry.keyBot ? 1 : entry.cohort;
        if (entry.charId == 0 || group == 0 || group >= best.size() || entry.sage)
        {
            continue;
        }
        const auto* now = best[group];
        if (now == nullptr || entry.level > now->level || (entry.level == now->level && entry.charId < now->charId))
        {
            best[group] = &entry;
        }
    }
    for (uint8 group = 1; group < best.size(); ++group)
    {
        if (best[group] != nullptr)
        {
            gShellLeaders.insert(best[group]->charId);
            gShellLeaderNames[group] = best[group]->name;
            ShowInfoFmt("bots: {} leads {} in {}", best[group]->name, cohortWord(group) != nullptr ? cohortWord(group) : "keystone", playerLsName());
        }
    }
}

auto shellLeaderName(const uint8 group) -> std::string
{
    return sageBotsOn() && group < gShellLeaderNames.size() ? gShellLeaderNames[group] : std::string{};
}

auto shellLeader(const uint32 charId) -> bool
{
    return sageBotsOn() && gShellLeaders.contains(charId);
}

auto playerShellKind(const CCharEntity* PChar) -> uint8
{
    if (PChar == nullptr || sageShellId == 0)
    {
        return 0;
    }
    if (PChar->PLinkshell1 != nullptr && PChar->PLinkshell1->getID() == sageShellId)
    {
        return MESSAGE_LINKSHELL;
    }
    if (PChar->PLinkshell2 != nullptr && PChar->PLinkshell2->getID() == sageShellId)
    {
        return MESSAGE_LINKSHELL2;
    }
    return 0;
}

auto keystoneSecondSlot(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && keyShellId != 0 && PChar->PLinkshell2 != nullptr && PChar->PLinkshell2->getID() == keyShellId;
}

auto yamatoSecondSlot(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && jpShellId != 0 && PChar->PLinkshell2 != nullptr && PChar->PLinkshell2->getID() == jpShellId;
}

auto famigliaSecondSlot(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && windyShellId != 0 && PChar->PLinkshell2 != nullptr && PChar->PLinkshell2->getID() == windyShellId;
}

auto haremSecondSlot(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && haremShellId != 0 && PChar->PLinkshell2 != nullptr && PChar->PLinkshell2->getID() == haremShellId;
}

// Real players in the Wanderers linkshell right now, by name.
auto linkshellPlayers() -> std::vector<std::string>
{
    return realMembers(shellId);
}

auto keystonePlayers() -> std::vector<std::string>
{
    return realMembers(keyShellId);
}

auto yamatoPlayers() -> std::vector<std::string>
{
    return realMembers(jpShellId);
}

auto famigliaPlayers() -> std::vector<std::string>
{
    return realMembers(windyShellId);
}

auto haremPlayers() -> std::vector<std::string>
{
    return realMembers(haremShellId);
}

void linkshellUpkeep(Bot& bot, sol::state& lua, const timer::time_point tick)
{
    auto* PChar = bot.entity();
    // A zone change has no inventory to take a pearl, and must not burn the 30 second gap.
    // The first tick back in a zone tries again, then SaveCharEquip keeps it across the next zone.
    if ((shellId == 0 && keyShellId == 0 && jpShellId == 0 && windyShellId == 0 && haremShellId == 0 && sageShellId == 0) || PChar == nullptr || charZoning(PChar))
    {
        return;
    }
    if (!throttle(bot, 0x90000, 0, std::chrono::seconds(30), tick))
    {
        return;
    }

    const auto  wanderers = settings::get<std::string>("bots.LINKSHELL");
    const auto  keyName   = keyLinkshell();
    const auto  jpName    = jpLinkshell();
    const auto  windyName = windyLinkshell();
    const auto  haremName = haremLinkshell();
    std::string script;
    // A Sage wears the players' shell and no other group's: not Wanderers either.
    const bool  sage          = sageBot(bot);
    const auto  sageName      = sage || shellLeader(bot.charId) ? playerLsName() : std::string{};
    const bool  lead          = !sage && shellLeader(bot.charId);
    const bool  wantSage      = (sage || lead) && sageShellId != 0 && !wearingId(PChar, sageShellId);
    const bool  wantWanderers = shellId != 0 && member(bot.charId) && PChar->PLinkshell1 == nullptr && !sage;
    const bool  wantKey       = keyBotsOn() && bot.keyBot && keyShellId != 0 && !wearingId(PChar, keyShellId);
    const bool  wantJp        = jpBotsOn() && bot.jpBot && jpShellId != 0 && !wearingId(PChar, jpShellId);
    const bool  wantWindy     = windyBotsOn() && bot.windyBot && windyShellId != 0 && !wearingId(PChar, windyShellId);
    const bool  wantHarem     = haremOn() && bot.haremBot && haremShellId != 0 && !wearingId(PChar, haremShellId);
    if (wantWanderers && lettersOnly(wanderers) && findPearl(PChar, shellId) == nullptr && ensureRoom(PChar, lua))
    {
        script += fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, wanderers);
    }
    if (wantKey && lettersOnly(keyName) && findPearl(PChar, keyShellId) == nullptr && ensureRoom(PChar, lua))
    {
        script += fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, keyName);
    }
    if (wantJp && lettersOnly(jpName) && findPearl(PChar, jpShellId) == nullptr && ensureRoom(PChar, lua))
    {
        script += fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, jpName);
    }
    if (wantWindy && lettersOnly(windyName) && findPearl(PChar, windyShellId) == nullptr && ensureRoom(PChar, lua))
    {
        script += fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, windyName);
    }
    if (wantHarem && lettersOnly(haremName) && findPearl(PChar, haremShellId) == nullptr && ensureRoom(PChar, lua))
    {
        script += fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, haremName);
    }
    if (wantSage && lettersOnly(sageName) && findPearl(PChar, sageShellId) == nullptr && ensureRoom(PChar, lua))
    {
        script += fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, sageName);
    }

    // Players who asked for one. A JP bot hands out Yamato, a Famiglia bot Famiglia, a Harem bot VanadielsHarem, a key bot Keystone, anyone else Wanderers.
    // Names are letters only, so they go into the script as they are.
    const bool giveJp    = offersYamato(bot);
    const bool giveWindy = !giveJp && offersFamiglia(bot);
    const bool giveHarem = !giveJp && !giveWindy && offersHarem(bot);
    const bool giveKey   = !giveJp && !giveWindy && !giveHarem && offersKeystone(bot);
    const auto giveId    = giveJp ? jpShellId : giveWindy ? windyShellId : giveHarem ? haremShellId : giveKey ? keyShellId : shellId;
    const auto giveName  = giveJp ? jpName : giveWindy ? windyName : giveHarem ? haremName : giveKey ? keyName : wanderers;
    std::vector<std::string> given;
    if (giveId != 0 && lettersOnly(giveName))
    {
        for (const auto& player : bot.pearlFor)
        {
            auto* PPlayer = zoneutils::GetCharByName(player);
            if (PPlayer == nullptr || isPoolChar(PPlayer->id) || wearingId(PPlayer, giveId) || findPearl(PPlayer, giveId) != nullptr ||
                !std::ranges::all_of(player, [](const char c) { return std::isalpha(static_cast<unsigned char>(c)); }))
            {
                continue;
            }
            script += fmt::format("do local p = GetPlayerByName('{}'); if p ~= nil then p:addLinkpearl('{}', false) end end\n", player, giveName);
            ShowInfoFmt("bots: {} gives {} a linkpearl", bot.name, player);
            given.push_back(player);
        }
    }
    bot.pearlFor.clear();

    if (!script.empty())
    {
        if (const auto result = lua.safe_script(script, sol::script_pass_on_error); !result.valid())
        {
            const sol::error err = result;
            ShowErrorFmt("bots: linkpearls for {} failed: {}", bot.name, err.what());
        }
        else
        {
            for (const auto& player : given)
            {
                noteEvent(bot, fmt::format("gave {} a linkpearl", player));
            }
        }
    }

    // Worn in the first slot, the way addLinkpearl equips the second.
    if (wantWanderers)
    {
        equipPearl(PChar, findPearl(PChar, shellId), 1);
    }

    // Slot 2 when Wanderers is already in slot 1. Otherwise Keystone takes slot 1.
    if (wantKey)
    {
        const bool wanderersOn = PChar->PLinkshell1 != nullptr && shellId != 0 && PChar->PLinkshell1->getID() == shellId;
        equipPearl(PChar, findPearl(PChar, keyShellId), wanderersOn ? 2 : 1);
    }

    // Same slot rule for Yamato. A JP bot is not a key bot, so the two pearls are never both equipped here.
    if (wantJp)
    {
        const bool wanderersOn = PChar->PLinkshell1 != nullptr && shellId != 0 && PChar->PLinkshell1->getID() == shellId;
        equipPearl(PChar, findPearl(PChar, jpShellId), wanderersOn ? 2 : 1);
    }

    // Same slot rule for Famiglia.
    if (wantWindy)
    {
        const bool wanderersOn = PChar->PLinkshell1 != nullptr && shellId != 0 && PChar->PLinkshell1->getID() == shellId;
        equipPearl(PChar, findPearl(PChar, windyShellId), wanderersOn ? 2 : 1);
    }

    // Same slot rule for the Harem.
    if (wantHarem)
    {
        const bool wanderersOn = PChar->PLinkshell1 != nullptr && shellId != 0 && PChar->PLinkshell1->getID() == shellId;
        equipPearl(PChar, findPearl(PChar, haremShellId), wanderersOn ? 2 : 1);
    }

    // A Sage: slot 1 when it is free, otherwise slot 2 (a Wanderers pearl from before the flag stays where it is).
    // A shell leader keeps its own group's pearl and takes whichever slot is free; with both taken it waits.
    if (wantSage && sage)
    {
        equipPearl(PChar, findPearl(PChar, sageShellId), PChar->PLinkshell1 == nullptr ? 1 : 2);
    }
    else if (wantSage && (PChar->PLinkshell1 == nullptr || PChar->PLinkshell2 == nullptr))
    {
        equipPearl(PChar, findPearl(PChar, sageShellId), PChar->PLinkshell1 == nullptr ? 1 : 2);
    }
    else if (wantSage && shellId != 0)
    {
        // Both slots full: a leader trades its Wanderers pearl for the players' shell (Bitugatu wore
        // Wanderers + Famiglia and held the Waypoint pearl unworn). The group's own pearl stays.
        // Same order as the client's linkshell equip: leave the old shell's online list, then bind.
        const uint8 lsNum = PChar->PLinkshell1 != nullptr && PChar->PLinkshell1->getID() == shellId ? 1
                            : PChar->PLinkshell2 != nullptr && PChar->PLinkshell2->getID() == shellId ? 2
                                                                                                    : 0;
        auto* PWaypoint = lsNum != 0 ? findPearl(PChar, sageShellId) : nullptr;
        auto* POld      = lsNum != 0 ? PChar->getLinkshell(lsNum == 2 ? SLOT_LINK2 : SLOT_LINK1) : nullptr;
        if (PWaypoint != nullptr && POld != nullptr && POld->GetLSID() == shellId)
        {
            linkshell::DelOnlineMember(PChar, POld);
            if (equipPearl(PChar, PWaypoint, lsNum))
            {
                ShowInfoFmt("bots: shell leader {} swaps Wanderers for {}", PChar->getName(), playerLsName());
            }
        }
    }

    // Already worn at login: the session row was copied then, and a pearl bound later
    // goes through equipPearl. This catches a worn pearl whose session id is still 0,
    // and logs once. Unchanged ids do not write.
    syncSessionLinkshells(PChar, false);
}

void retryCohortPearl(Bot& bot, sol::state& lua)
{
    auto* PChar = bot.entity();
    if (bot.leaving || PChar == nullptr || charZoning(PChar))
    {
        return;
    }
    const bool key   = keyBotsOn() && bot.keyBot && keyShellId != 0 && !wearingId(PChar, keyShellId);
    const bool jp    = jpBotsOn() && bot.jpBot && jpShellId != 0 && !wearingId(PChar, jpShellId);
    const bool windy = windyBotsOn() && bot.windyBot && windyShellId != 0 && !wearingId(PChar, windyShellId);
    const bool harem = haremOn() && bot.haremBot && haremShellId != 0 && !wearingId(PChar, haremShellId);
    if (!key && !jp && !windy && !harem)
    {
        return;
    }
    const auto  id    = jp ? jpShellId : windy ? windyShellId : harem ? haremShellId : keyShellId;
    const auto  name  = jp ? jpLinkshell() : windy ? windyLinkshell() : harem ? haremLinkshell() : keyLinkshell();
    const char* which = jp ? "yamato" : windy ? "famiglia" : harem ? "harem" : "keystone";
    if (!lettersOnly(name))
    {
        ShowInfoFmt("bots: {} retries {} pearl (no shell)", bot.name, which);
        return;
    }
    if (findPearl(PChar, id) == nullptr)
    {
        if (!ensureRoom(PChar, lua))
        {
            ShowInfoFmt("bots: {} retries {} pearl (inventory full)", bot.name, which);
            return;
        }
        const auto script = fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, name);
        if (const auto result = lua.safe_script(script, sol::script_pass_on_error); !result.valid())
        {
            const sol::error err = result;
            ShowErrorFmt("bots: {} retries {} pearl failed: {}", bot.name, which, err.what());
            return;
        }
    }
    const bool wanderersOn = PChar->PLinkshell1 != nullptr && shellId != 0 && PChar->PLinkshell1->getID() == shellId;
    const bool wore        = equipPearl(PChar, findPearl(PChar, id), wanderersOn ? 2 : 1) && wearingId(PChar, id);
    ShowInfoFmt("bots: {} retries {} pearl ({})", bot.name, which, wore ? "wearing" : "still off");
}

} // namespace bots
