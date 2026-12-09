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

uint32 shellId     = 0;
uint32 sageShellId = 0; // PLAYER_LS_NAME, while SAGE_BOTS is on. Real players get it from the server module

// Index is the cohort id: 1 Keystone, 2 Yamato, 3 Famiglia, 4 Harem. 0 is unused.
std::array<uint32, 5> cohortShellIds{};

// First worn shell wins when one bot qualifies for more than one. Not cohort-id order.
constexpr std::array<uint8, 4> kPearlPriority{ 2, 3, 4, 1 };

constexpr uint16 kSageColor = 0xF0F8; // only used if the shell has to be made here; the one-time SQL sets its own

auto shellIdOf(const uint8 id) -> uint32
{
    return id < cohortShellIds.size() ? cohortShellIds[id] : 0;
}

// The group's flag on this bot. The switch is checked by the caller (cohortOn).
auto botInCohort(const Bot& bot, const uint8 id) -> bool
{
    switch (id)
    {
        case 1:
            return bot.keyBot;
        case 2:
            return bot.jpBot;
        case 3:
            return bot.windyBot;
        case 4:
            return bot.haremBot;
        default:
            return false;
    }
}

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
    const auto wanderers = settingOr<std::string>("bots.LINKSHELL", std::string("Wanderers"));
    shellId              = openShell(wanderers, kColor);
    if (lettersOnly(wanderers))
    {
        ShowInfoFmt("bots: linkshell {} is {}", wanderers, shellId != 0 ? fmt::format("id {}", shellId) : std::string("unavailable"));
    }

    // A cohort shell only exists while that group is on. Off, this start does not create it or hand pearls out.
    cohortShellIds = {};
    sageShellId    = 0;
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
        if (row.id >= 1 && row.id < cohortShellIds.size())
        {
            cohortShellIds[row.id] = id;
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

auto offersCohort(const Bot& bot, const uint8 cohort) -> bool
{
    const auto* PChar = bot.entity();
    return cohortOn(cohort) && botInCohort(bot, cohort) && PChar != nullptr && wearingId(PChar, shellIdOf(cohort));
}

auto wearsCohortShell(const CCharEntity* PChar, const uint8 cohort) -> bool
{
    return PChar != nullptr && wearingId(PChar, shellIdOf(cohort));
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
        if (entry.charId == 0 || group == 0 || group >= best.size() || entry.sage || entry.crafter != 0) // Grok merge fix round (Claude #2)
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

auto cohortSecondSlot(const CCharEntity* PChar, const uint8 cohort) -> bool
{
    const auto id = shellIdOf(cohort);
    return PChar != nullptr && id != 0 && PChar->PLinkshell2 != nullptr && PChar->PLinkshell2->getID() == id;
}

// Callers only ask whether any real player is in the shell, so this stops at the first one.
auto cohortHasPlayers(const uint8 cohort) -> bool
{
    const auto id = cohort == 0 ? shellId : shellIdOf(cohort);
    if (auto* PShell = id != 0 ? linkshell::GetLinkshell(id) : nullptr)
    {
        for (const auto* PMember : PShell->members)
        {
            if (!isPoolChar(PMember->id))
            {
                return true;
            }
        }
    }
    return false;
}

void linkshellUpkeep(Bot& bot, sol::state& lua, const timer::time_point tick)
{
    auto* PChar = bot.entity();
    // A zone change has no inventory to take a pearl, and must not burn the 30 second gap.
    // The first tick back in a zone tries again, then SaveCharEquip keeps it across the next zone.
    const bool anyCohort = std::ranges::any_of(cohortShellIds, [](const uint32 id) { return id != 0; });
    if ((shellId == 0 && !anyCohort && sageShellId == 0) || PChar == nullptr || charZoning(PChar))
    {
        return;
    }
    if (!throttle(bot, 0x90000, 0, std::chrono::seconds(30), tick))
    {
        return;
    }

    const auto wanderers = settingOr<std::string>("bots.LINKSHELL", std::string("Wanderers"));
    // Same read order as the old named getters: Keystone, Yamato, Famiglia, Harem.
    std::array<std::string, 5> shellName;
    std::array<bool, 5>        wantCohort{};
    for (uint8 id = 1; id <= 4; ++id)
    {
        shellName[id]  = cohortShell(id);
        wantCohort[id] = cohortOn(id) && botInCohort(bot, id) && shellIdOf(id) != 0 && !wearingId(PChar, shellIdOf(id));
    }
    std::string script;
    // A Sage wears the players' shell and no other group's: not Wanderers either.
    const bool  sage          = sageBot(bot);
    const auto  sageName      = sage || shellLeader(bot.charId) ? playerLsName() : std::string{};
    const bool  lead          = !sage && shellLeader(bot.charId);
    const bool  wantSage      = (sage || lead) && sageShellId != 0 && !wearingId(PChar, sageShellId);
    const bool  wantWanderers = shellId != 0 && member(bot.charId) && PChar->PLinkshell1 == nullptr && !sage;
    if (wantWanderers && lettersOnly(wanderers) && findPearl(PChar, shellId) == nullptr && ensureRoom(PChar, lua))
    {
        script += fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, wanderers);
    }
    for (uint8 id = 1; id <= 4; ++id)
    {
        if (wantCohort[id] && lettersOnly(shellName[id]) && findPearl(PChar, shellIdOf(id)) == nullptr && ensureRoom(PChar, lua))
        {
            script += fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, shellName[id]);
        }
    }
    if (wantSage && lettersOnly(sageName) && findPearl(PChar, sageShellId) == nullptr && ensureRoom(PChar, lua))
    {
        script += fmt::format("do local p = GetPlayerByID({}); if p ~= nil then p:addLinkpearl('{}', false) end end\n", PChar->id, sageName);
    }

    // Players who asked for one. A JP bot hands out Yamato, a Famiglia bot Famiglia, a Harem bot VanadielsHarem, a key bot Keystone, anyone else Wanderers.
    // Names are letters only, so they go into the script as they are.
    uint8 giveCohort = 0;
    for (const auto id : kPearlPriority)
    {
        if (offersCohort(bot, id))
        {
            giveCohort = id;
            break;
        }
    }
    const auto giveId   = giveCohort != 0 ? shellIdOf(giveCohort) : shellId;
    const auto giveName = giveCohort != 0 ? shellName[giveCohort] : wanderers;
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

    // Slot 2 when Wanderers is already in slot 1. Otherwise the cohort pearl takes slot 1.
    // Id order, so a bot flagged for two groups still equips Keystone, then Yamato, then Famiglia, then the Harem.
    for (uint8 id = 1; id <= 4; ++id)
    {
        if (!wantCohort[id])
        {
            continue;
        }
        const bool wanderersOn = PChar->PLinkshell1 != nullptr && shellId != 0 && PChar->PLinkshell1->getID() == shellId;
        equipPearl(PChar, findPearl(PChar, shellIdOf(id)), wanderersOn ? 2 : 1);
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
    uint8 picked = 0;
    for (const auto id : kPearlPriority)
    {
        if (cohortOn(id) && botInCohort(bot, id) && shellIdOf(id) != 0 && !wearingId(PChar, shellIdOf(id)))
        {
            picked = id;
            break;
        }
    }
    if (picked == 0)
    {
        return;
    }
    const auto  id    = shellIdOf(picked);
    const auto  name  = cohortShell(picked);
    const char* which = cohortWord(picked);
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
