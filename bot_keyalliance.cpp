//
// Keystone and Yamato alliances with no real player required.
//
//   The bot who holds the run's entry item leads. That party invites up to two
//   other full parties of the same cohort. KEY_ALLIANCE false leaves this file dormant.
//

#include "bots.h"

#include "common/logging.h"

#include "data/enums/key_item.h"

#include "map/alliance.h"
#include "map/entities/char_entity.h"
#include "map/enums/chat_message_type.h"
#include "map/packet_system.h"
#include "map/packets/c2s/0x077_group_change2.h"
#include "map/party.h"
#include "map/status_effect_container.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace bots
{

namespace
{

// Sky god pops and Kirin's seals. Counted only while SKY is on.
constexpr uint16 kSkyItems[] = {
    1404, 1405, 1406, 1407, // seals of Genbu, Seiryu, Byakko, Suzaku
    1418, 1419,             // gem of the east, springstone
    1420, 1421,             // gem of the south, summerstone
    1422, 1423,             // gem of the west, autumnstone
    1424, 1425,             // gem of the north, winterstone
};

// Jailer of Love. Counted only while SEA is on.
constexpr uint16 kSeaItems[] = { 1847, 1848, 1849 }; // fifth, fourth, sixth virtue

struct Clock
{
    timer::time_point next{};
    timer::time_point waited{};
};

struct Run
{
    timer::time_point since{};
    bool              sawEvent{};
    bool              sawDynamis{};
};

Clock                   gClock[4]{};
std::map<uint32, Run>   gRuns[4]{};

auto cohortName(const uint8 cohort) -> const char*
{
    if (const char* word = cohortWord(cohort))
    {
        return word;
    }
    return "keystone";
}

auto eventZone(const xi::ZoneId zone) -> bool
{
    switch (zone)
    {
        case xi::ZoneId::HallOfTheGods:
        case xi::ZoneId::RuaunGardens:
        case xi::ZoneId::TheShrineOfRuavitau:
        case xi::ZoneId::Altaieu:
        case xi::ZoneId::GrandPalaceOfHuxzoi:
        case xi::ZoneId::TheGardenOfRuhmet:
            return true;
        default:
            return dynamisZone(zone);
    }
}

template <std::size_t N>
auto holdsAny(CCharEntity* PChar, const uint16 (&ids)[N]) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    for (const auto id : ids)
    {
        if (charutils::getItemCount(PChar, id) > 0)
        {
            return true;
        }
    }
    return false;
}

// Lowest character id wins, so the same bot leads every check.
auto prefer(Bot* const current, Bot& candidate) -> Bot*
{
    if (current == nullptr || candidate.charId < current->charId)
    {
        return &candidate;
    }
    return current;
}

auto partyAtEndgame(const CParty* PParty) -> bool;

// Prismatic Hourglass while DYNAMIS is on, otherwise a Sky or Sea pop item while that switch is on.
auto entryHolder(const uint8 cohort, std::vector<Bot>& online) -> Bot*
{
    Bot* glass = nullptr;
    Bot* sky   = nullptr;
    Bot* sea   = nullptr;
    for (auto& bot : online)
    {
        if (botCohort(bot) != cohort || bot.leaving)
        {
            continue;
        }
        auto* PChar = bot.entity();
        if (PChar == nullptr)
        {
            continue;
        }
        // A member below the duty level does not lead the alliance into the event.
        // A party with anyone below that level is left out, so the lower member is not walked to the entrance.
        if (endgameWakeOn() && (PChar->GetMLevel() < kEndgameLevel || (PChar->PParty != nullptr && !partyAtEndgame(PChar->PParty))))
        {
            continue;
        }
        if (dynamisOn() && hasPrismaticHourglass(bot))
        {
            glass = prefer(glass, bot);
        }
        if (skyOn() && holdsAny(PChar, kSkyItems))
        {
            sky = prefer(sky, bot);
        }
        if (seaOn() && holdsAny(PChar, kSeaItems))
        {
            sea = prefer(sea, bot);
        }
    }
    if (glass != nullptr)
    {
        return glass;
    }
    if (sky != nullptr)
    {
        return sky;
    }
    return sea;
}

auto findBot(std::vector<Bot>& online, const uint32 charId) -> Bot*
{
    for (auto& bot : online)
    {
        if (bot.charId == charId)
        {
            return &bot;
        }
    }
    return nullptr;
}

struct HeadCount
{
    int  pcs{};
    bool real{};
};

auto headCount(const CParty* PParty) -> HeadCount
{
    HeadCount count;
    if (PParty == nullptr)
    {
        return count;
    }
    for (const auto* PMember : PParty->members)
    {
        if (PMember == nullptr || PMember->objtype != TYPE_PC)
        {
            continue;
        }
        ++count.pcs;
        if (!isPoolChar(PMember->id))
        {
            count.real = true;
        }
    }
    return count;
}

// Every PC in the party is at the duty level. One lower member keeps the whole party out.
auto partyAtEndgame(const CParty* PParty) -> bool
{
    if (PParty == nullptr)
    {
        return false;
    }
    for (const auto* PMember : PParty->members)
    {
        if (PMember == nullptr || PMember->objtype != TYPE_PC)
        {
            continue;
        }
        if (PMember->GetMLevel() < kEndgameLevel)
        {
            return false;
        }
    }
    return true;
}

// Same zone, or a city this process can zone to. No zone-wide scan: the other party leader is already online.
auto partyInReach(const CCharEntity* PLeader, const CCharEntity* POther) -> bool
{
    if (PLeader == nullptr || POther == nullptr || PLeader->loc.zone == nullptr || POther->loc.zone == nullptr)
    {
        return false;
    }
    if (PLeader->getZone() == POther->getZone())
    {
        return true;
    }
    const auto mask = static_cast<uint16>(POther->loc.zone->GetTypeMask());
    if ((mask & static_cast<uint16>(xi::ZoneType::City)) == 0)
    {
        return false;
    }
    const auto zone = POther->getZone();
    if (splitMode() && !zoneLocal(zone))
    {
        return zonePort(zone) != 0;
    }
    return true;
}

// 0x077 Group Change 2, Kind Party, ChangeKind SetPartyLeader. The current leader sends it
// (0x077_group_change2.cpp validate requires isPartyLeader). AssignPartyRole then SetLeader.
void handPartyLead(Bot& leader, PacketSystem& packets, const std::string& name)
{
    auto  packet = makePacket<GP_CLI_COMMAND_GROUP_CHANGE2>();
    auto* change = packet->as<GP_CLI_COMMAND_GROUP_CHANGE2>();
    std::memset(change->sName, 0, sizeof(change->sName));
    const auto bytes = std::min(name.size(), sizeof(change->sName) - 1);
    std::memcpy(change->sName, name.data(), bytes);
    change->Kind       = static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_CHANGE2_KIND::Party);
    change->ChangeKind = static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_CHANGE2_CHANGEKIND::SetPartyLeader);
    send(leader, packets, *packet);
}

struct AllianceView
{
    bool real{};
    bool inEvent{};
    bool inDynamis{};
    bool status{};
};

auto viewAlliance(CAlliance* PAlliance) -> AllianceView
{
    AllianceView seen;
    if (PAlliance == nullptr)
    {
        return seen;
    }
    for (auto* PParty : PAlliance->partyList)
    {
        if (PParty == nullptr)
        {
            continue;
        }
        for (auto* PMember : PParty->members)
        {
            auto* PChar = dynamic_cast<CCharEntity*>(PMember);
            if (PChar == nullptr || PChar->objtype != TYPE_PC)
            {
                continue;
            }
            if (!isPoolChar(PChar->id))
            {
                seen.real = true;
            }
            if (PChar->loc.zone != nullptr)
            {
                const auto zone = PChar->getZone();
                if (eventZone(zone))
                {
                    seen.inEvent = true;
                }
                if (dynamisZone(zone))
                {
                    seen.inDynamis = true;
                }
            }
            if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Dynamis))
            {
                seen.status = true;
            }
        }
    }
    return seen;
}

// 0x06F Kind Alliance on each party leader. That is the leave leaveOrBreakUp sends before a
// party breakup (sendAllianceLeave). leaveOrBreakUp(true) would also send 0x070 Kind Party
// and disband the party, which formParties would rebuild. The parties stay.
void dissolve(const uint8 cohort, const std::vector<Bot*>& leaders, PacketSystem& packets, const uint32 allianceId)
{
    ShowInfoFmt("bots: {} alliance {} ends", cohortName(cohort), allianceId);
    for (auto* leader : leaders)
    {
        if (leader != nullptr)
        {
            leaveAlliance(*leader, packets);
        }
    }
}

// True when an alliance of this cohort was broken this pass.
auto endRuns(const uint8 cohort, std::vector<Bot>& online, PacketSystem& packets, const timer::time_point tick) -> bool
{
    struct Snap
    {
        CAlliance*        alliance{};
        std::vector<Bot*> leaders;
    };
    std::map<uint32, Snap> snaps;
    for (auto& bot : online)
    {
        if (botCohort(bot) != cohort || bot.leaving)
        {
            continue;
        }
        auto* PChar = bot.entity();
        if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || PChar->PParty->m_PAlliance == nullptr)
        {
            continue;
        }
        auto* PAlliance = PChar->PParty->m_PAlliance;
        auto* PMain     = PAlliance->getMainParty();
        auto* PLead     = PMain != nullptr ? dynamic_cast<CCharEntity*>(PMain->GetLeader()) : nullptr;
        if (PLead == nullptr || !isPoolChar(PLead->id) || poolCohort(PLead->id) != cohort)
        {
            continue;
        }
        auto& snap    = snaps[PAlliance->m_AllianceID];
        snap.alliance = PAlliance;
        snap.leaders.push_back(&bot);
    }

    bool ended = false;
    auto& runs = gRuns[cohort];
    for (auto it = runs.begin(); it != runs.end();)
    {
        if (!snaps.contains(it->first))
        {
            it = runs.erase(it);
        }
        else
        {
            ++it;
        }
    }

    const auto idleMin = keyAllianceIdleMinutes();
    for (auto& [id, snap] : snaps)
    {
        const auto seen = viewAlliance(snap.alliance);
        auto&      run  = runs[id];
        if (run.since == timer::time_point{})
        {
            run.since = tick;
        }
        if (seen.inEvent)
        {
            run.sawEvent = true;
        }
        if (seen.inDynamis || seen.status)
        {
            run.sawDynamis = true;
        }
        // A real player keeps the raid. The idle clock starts again once they are gone.
        if (seen.real)
        {
            run.since = tick;
            continue;
        }
        const bool runOver = run.sawDynamis && !seen.inDynamis && !seen.status;
        const bool idle    = !run.sawEvent && idleMin > 0 && tick - run.since >= std::chrono::minutes(idleMin);
        if (runOver || idle)
        {
            dissolve(cohort, snap.leaders, packets, id);
            runs.erase(id);
            ended = true;
        }
    }
    return ended;
}

auto otherCohortReady(const uint8 cohort, std::vector<Bot>& online) -> bool
{
    for (auto& bot : online)
    {
        const auto theirs = botCohort(bot);
        if (theirs == 0 || theirs == cohort || bot.leaving)
        {
            continue;
        }
        auto* PChar = bot.entity();
        if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar)
        {
            continue;
        }
        const auto count = headCount(PChar->PParty);
        if (count.pcs >= 5 && !count.real)
        {
            return true;
        }
    }
    return false;
}

void formAlliance(const uint8 cohort, Bot& holder, std::vector<Bot>& online, PacketSystem& packets)
{
    auto* PChar = holder.entity();
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return;
    }
    auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
    // A real player who already leads this party keeps it. They are not replaced on the timer.
    if (PLead == nullptr || !isPoolChar(PLead->id))
    {
        return;
    }
    if (PLead != PChar)
    {
        auto* leadBot = findBot(online, PLead->id);
        if (leadBot == nullptr)
        {
            return;
        }
        handPartyLead(*leadBot, packets, holder.name);
        ShowInfoFmt("bots: {} hands the lead to {}", leadBot->name, holder.name);
        if (PChar->PParty->GetLeader() != PChar)
        {
            return;
        }
    }

    // Anyone under 75 in this party would be walked to the entrance with the alliance.
    if (endgameWakeOn() && !partyAtEndgame(PChar->PParty))
    {
        return;
    }

    auto* PAlliance = PChar->PParty->m_PAlliance;
    if (PAlliance != nullptr && PAlliance->getMainParty() != PChar->PParty)
    {
        return;
    }
    int parties = 1;
    if (PAlliance != nullptr)
    {
        parties = static_cast<int>(PAlliance->partyList.size());
    }
    int room = 3 - parties;
    if (room > 2)
    {
        room = 2;
    }
    if (room < 0)
    {
        room = 0;
    }

    struct Candidate
    {
        Bot*   bot{};
        uint16 targid{};
    };
    std::vector<Candidate> candidates;
    for (auto& bot : online)
    {
        if (&bot == &holder || bot.leaving || botCohort(bot) != cohort)
        {
            continue;
        }
        auto* POther = bot.entity();
        if (POther == nullptr || charZoning(POther) || POther->PParty == nullptr || POther->PParty->GetLeader() != POther || POther->PParty->m_PAlliance != nullptr || bot.mission)
        {
            continue;
        }
        if (POther->InvitePending.entity.UniqueNo != 0)
        {
            continue;
        }
        const auto count = headCount(POther->PParty);
        if (count.real || count.pcs < 5 || !partyInReach(PChar, POther))
        {
            continue;
        }
        if (endgameWakeOn() && !partyAtEndgame(POther->PParty))
        {
            continue;
        }
        const auto targid = POther->getZone() == PChar->getZone() ? POther->targid : static_cast<uint16>(0);
        candidates.push_back(Candidate{ &bot, targid });
    }
    std::ranges::sort(candidates, [](const Candidate& a, const Candidate& b) { return a.bot->charId < b.bot->charId; });
    if (static_cast<int>(candidates.size()) > room)
    {
        candidates.resize(static_cast<std::size_t>(room));
    }
    for (const auto& candidate : candidates)
    {
        sendAllianceInvite(holder, packets, candidate.bot->charId, candidate.targid);
    }

    const bool skipped = otherCohortReady(cohort, online);
    std::string detail;
    if (!candidates.empty())
    {
        detail = " invites " + candidates[0].bot->name;
        for (std::size_t i = 1; i < candidates.size(); ++i)
        {
            detail += " and ";
            detail += candidates[i].bot->name;
        }
    }
    else if (parties >= 2)
    {
        detail = fmt::format(" with {} parties", parties);
    }
    if (skipped)
    {
        detail += ", skips the other cohort";
    }
    if (!detail.empty())
    {
        ShowInfoFmt("bots: {} alliance {}{}", cohortName(cohort), holder.name, detail);
    }
    else
    {
        ShowInfoFmt("bots: {} alliance leader {}", cohortName(cohort), holder.name);
    }
}

void cohortPass(const uint8 cohort, std::vector<Bot>& online, PacketSystem& packets, const timer::time_point tick)
{
    // gClock is Keystone, Yamato, and Famiglia. Cohort 4 hunts NMs and must not walk Sky, Sea, or Dynamis.
    if (cohort >= std::size(gClock))
    {
        return;
    }
    auto& clock = gClock[cohort];
    if (clock.next != timer::time_point{} && tick < clock.next)
    {
        return;
    }
    const auto minutes = std::max<uint32>(keyAllianceMinutes(), 1);
    clock.next         = tick + std::chrono::minutes(minutes);

    const bool ended = endRuns(cohort, online, packets, tick);
    // Entering Sky, Sea, or Dynamis waits until six of this cohort are at 75. Parties, missions, and camps still run.
    if (endgameWakeOn() && !endgameDutyReady(cohort, "alliance", kEndgameLevel))
    {
        return;
    }
    auto*      holder = entryHolder(cohort, online);
    if (holder == nullptr)
    {
        if (clock.waited == timer::time_point{} || tick - clock.waited >= std::chrono::hours(1))
        {
            clock.waited = tick;
            ShowInfoFmt("bots: {} alliance waits (no entry item)", cohortName(cohort));
        }
        return;
    }
    // The leave is still settling. The next pass invites.
    if (ended)
    {
        return;
    }
    formAlliance(cohort, *holder, online, packets);
}

} // namespace

auto hasPrismaticHourglass(const Bot& bot) -> bool
{
    const auto* PChar = bot.entity();
    return PChar != nullptr && charutils::hasKeyItem(PChar, xi::KeyItem::PrismaticHourglass);
}

void keyAllianceTick(std::vector<Bot>& online, PacketSystem& packets, const timer::time_point tick)
{
    if (!keyAllianceOn())
    {
        return;
    }
    for (const auto& row : cohortRows())
    {
        if (row.on && row.id < std::size(gClock))
        {
            cohortPass(row.id, online, packets, tick);
        }
    }
}

auto keyAllianceGather(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->m_PAlliance == nullptr)
    {
        return false;
    }
    const auto cohort = botCohort(bot);
    if (cohort == 0)
    {
        return false;
    }
    // A Harem alliance follows the hunt leader. Her own party keeps the NM walk.
    if (cohort == 4)
    {
        if (!haremNmOn())
        {
            return false;
        }
        auto* PMain = PChar->PParty->m_PAlliance->getMainParty();
        if (PMain == nullptr || PMain == PChar->PParty)
        {
            return false;
        }
        auto* PLead = dynamic_cast<CCharEntity*>(PMain->GetLeader());
        return PLead != nullptr && isPoolChar(PLead->id) && poolCohort(PLead->id) == 4;
    }
    if (!keyAllianceOn())
    {
        return false;
    }
    auto* PMain = PChar->PParty->m_PAlliance->getMainParty();
    if (PMain == nullptr)
    {
        return false;
    }
    auto* PLead = dynamic_cast<CCharEntity*>(PMain->GetLeader());
    return PLead != nullptr && isPoolChar(PLead->id) && poolCohort(PLead->id) == cohort;
}

auto keyAllianceAccepts(const Bot& bot, const uint32 fromId) -> bool
{
    const auto cohort = botCohort(bot);
    if (cohort == 4)
    {
        return haremNmOn() && isPoolChar(fromId) && poolCohort(fromId) == 4;
    }
    if (!keyAllianceOn() || !isPoolChar(fromId))
    {
        return false;
    }
    return cohort != 0 && poolCohort(fromId) == cohort;
}

// One bot speaks the refusal. The leader, or the lowest id when a real player already leads.
auto speaksForParty(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
    if (PLead != nullptr && isPoolChar(PLead->id))
    {
        return PLead == PChar;
    }
    uint32 lowest = 0;
    bool   found  = false;
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember == nullptr || PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
        {
            continue;
        }
        if (!found || PMember->id < lowest)
        {
            lowest = PMember->id;
            found  = true;
        }
    }
    return found && PChar->id == lowest;
}

// The leader was in a cutscene when the member asked. One pending player. A later tick sends 0x077.
std::map<uint32, uint32> leadHandoff;

// Party chat from a real member: "lead", "leader", or "make me leader".
// KEY_ALLIANCE off still hands a pool party or a cohort party over. One bot sends 0x077.
// A member swallows the line, so it does not answer "jp only" and does not send a second packet.
auto keyAllianceTakeLead(Bot& bot, PacketSystem& packets, const uint8 kind, const std::string& from, const std::string& text) -> bool
{
    if (kind != MESSAGE_PARTY && kind != MESSAGE_NS_PARTY)
    {
        return false;
    }
    // Only a clear request: "make me leader", "can i lead", "give me lead", or "lead"/"leader" as the whole line.
    // "you lead, I'll follow" or "follow the leader" must not hand the lead over.
    const auto lower = lowerCase(text);
    std::string bare = lower;
    std::erase_if(bare, [](const char c) { return c == '?' || c == '!' || c == '.' || c == ' ' || c == ','; });
    const bool request = saysPhrase(lower, { "make me leader", "make me lead", "make me the leader", "can i lead", "let me lead", "give me lead",
                                             "give me leader", "pass me lead", "pass lead", "i'll lead", "ill lead", "i will lead" }) ||
                         bare == "lead" || bare == "leader" || bare == "lead?" || bare == "leadpls" || bare == "leaderpls";
    if (followLineNegated(lower) || !request)
    {
        return false;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }

    CCharEntity* PFrom = nullptr;
    for (auto* PMember : PChar->PParty->members)
    {
        auto* PCandidate = dynamic_cast<CCharEntity*>(PMember);
        if (PCandidate != nullptr && PCandidate->getName() == from)
        {
            PFrom = PCandidate;
            break;
        }
    }
    if (PFrom == nullptr)
    {
        PFrom = zoneutils::GetCharByName(from);
    }
    // Another bot's "lead" is not this request. The rest of chat still sees it.
    if (PFrom != nullptr && isPoolChar(PFrom->id))
    {
        return false;
    }
    // Not loaded here (another map, or mid-zone): don't refuse a real member we can't see. Party chat
    // only reaches party members, so stay quiet and let the line go on to the other handlers.
    if (PFrom == nullptr)
    {
        return false;
    }
    if (PFrom->PParty != PChar->PParty)
    {
        if (speaksForParty(PChar))
        {
            partySay(bot, "only a member of this party can take the lead");
        }
        return true;
    }

    // A real player already has the lead. Do not take it away, and do not send a second packet.
    if (auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader()); PLead != nullptr && !isPoolChar(PLead->id))
    {
        return true;
    }
    if (PChar->PParty->GetLeader() != PChar)
    {
        return true;
    }
    // 0x077 validate is blockedBy(InEvent). Sending now logs a handoff the server drops.
    if (PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear || PChar->isInEvent())
    {
        leadHandoff[PChar->id] = PFrom->id;
        return true;
    }
    leadHandoff.erase(PChar->id);
    handPartyLead(bot, packets, PFrom->getName());
    ShowInfoFmt("bots: {} hands the lead to {}", bot.name, PFrom->getName());
    return true;
}

void dropLeadHandoff(const uint32 charId)
{
    leadHandoff.erase(charId);
}

void deliverLeadHandoff(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    const auto it = leadHandoff.find(PChar->id);
    if (it == leadHandoff.end())
    {
        return;
    }
    if (PChar->loc.zone == nullptr || PChar->status != xi::Status::Normal || PChar->isInEvent() || PChar->PParty == nullptr)
    {
        return;
    }
    auto* PFrom = zoneutils::GetChar(it->second);
    if (PFrom == nullptr || isPoolChar(PFrom->id) || PFrom->PParty != PChar->PParty)
    {
        leadHandoff.erase(it);
        return;
    }
    if (auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader()); PLead != nullptr && !isPoolChar(PLead->id))
    {
        leadHandoff.erase(it);
        return;
    }
    if (PChar->PParty->GetLeader() != PChar)
    {
        leadHandoff.erase(it);
        return;
    }
    const auto name = PFrom->getName();
    leadHandoff.erase(it);
    handPartyLead(bot, packets, name);
    ShowInfoFmt("bots: {} hands the lead to {}", bot.name, name);
}

} // namespace bots
