//
// Key bots do their nation's missions 1-1, 1-2, and 1-3 by talking, trading, and fighting.
// With MISSION_RANK, after rank 2 they trade crystals to the home conquest guard until the
// next mission's rank bar. Rank points are only read. The trade packet is what changes them.
// MISSION_ABROAD adds 2-1 and Journey Abroad talks and trades, and stops at the foreign BCNM.
// MISSION_BCNM registers that BCNM, fights it, and finishes the win. The same runner is the
// Ghelsba door. Off, neither talk is sent, and Sandy 1-3 waits at the Hut Door.
// MISSION_TO_RANK6 adds 3-1, 3-3, Magicite, 5-1, and 5-2, including Qu'Bia and the
// Shadow Lord. It does not start the Zilart mission the 5-2 finish adds.
// MISSION_BEADEAUX, when that bot is on the Aurastone and missing a Qulun key item,
// walks Mysteries of Beadeaux before the stone. Those steps are in the rank-6 chains.
// Off, the Aurastone step still stops.
//
//   Mission state is only read. Gil, key items, and rank change inside the event finishes
//   the client packets reach. Nothing is granted from here. MISSIONS false drops a trip
//   and leaves every other bot alone. MISSION_RANK false skips the crystal trip only.
//   MISSION_ABROAD false leaves 2-1 and 2-3 out of the chain. MISSION_BCNM false leaves
//   the registration packet unsent. MISSION_TO_RANK6 false leaves 3-1 through 5-2 out
//   of the chain. MISSION_BEADEAUX false leaves the Qulun stop as it was. A cutscene
//   that is already open is still finished.
//

#include "bots.h"
#include "bot_trust_walk.h"

#include "bot_artifact.h"
#include "bot_qlog.h"
#include "bot_job_data.h"
#include "bot_mission_data.h"
#include "bot_npc_reach.h"
#include "bot_party_ready.h"
#include "bot_prey_window.h"
#include "bot_quest_group.h"
#include "bot_quest_fight.h"
#include "bot_route.h"
#include "bot_trust_pick.h"
#include "bot_subjob.h"
#include "bot_shard.h"
#include "bot_solo_pick.h"
#include "bot_farm_unplaced.h"
#include "bot_turnin_first.h"
#include "bot_job_nopath.h"

#include "common/logging.h"
#include "common/utils.h"

#include <array>
#include <cstring>
#include <ctime>

#include "data/enums/key_item.h"
#include "data/enums/zone.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/conquest_system.h"
#include "map/trade_container.h"
#include "map/entities/battle_entity.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/entities/npc_entity.h"
#include "map/entities/trust_entity.h"
#include "map/item_container.h"
#include "map/items/item.h"
#include "map/items/exdata/worn_item.h"
#include "map/items/item_equipment.h"
#include "map/items/transactions/item_claim.h"
#include "map/packet_system.h"
#include "map/status_effect.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/c2s/0x0dc_config.h"
#include "map/packets/c2s/0x036_item_transfer.h"
#include "map/packets/c2s/0x041_trophy_entry.h"
#include "map/packets/c2s/0x042_trophy_absence.h"
#include "map/packets/c2s/0x050_equip_set.h"
#include "map/packets/c2s/0x05b_eventend.h"
#include "map/packets/c2s/0x083_shop_buy.h"
#include "map/battlefield.h"
#include "map/battlefield_handler.h"
#include "map/packets/c2s/0x05c_eventendxzy.h"
#include "map/packets/c2s/0x05e_maprect.h"
#include "map/packets/c2s/0x0e8_camp.h"
#include "map/alliance.h"
#include "map/party.h"
#include "map/status_effect_container.h"
#include "map/treasure_pool.h"
#include "map/ability.h"
#include "map/lua/luautils.h"
#include "map/merit.h"
#include "map/notoriety_container.h"
#include "map/recast_container.h"
#include "map/roe.h"
#include "map/spell.h"
#include "map/utils/charutils.h"
#include "map/utils/itemutils.h"
#include "map/utils/zoneutils.h"

#include "common/enum_traits.h"
#include "map/zone.h"

#include "common/vana_time.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace bots
{

auto npcQueuePlace(CCharEntity* self, const position_t& at) -> int;

// Defined with the licence walker, outside the block below.
void holdLicence(uint32 id, timer::time_point until);

namespace
{

auto jobRainbow() -> ms::Fact*;
constexpr std::size_t kLbFactCount = 97;
auto                  lbFactAt(std::size_t index) -> const ms::Fact*;
auto                  factFrom(const ju::Step& step) -> ms::Fact;
auto                  jobFactRows() -> const std::vector<ms::Fact>&;
auto                  doorFactRows() -> const std::vector<ms::Fact>&;
auto                  exFactRows() -> const std::vector<ms::Fact>&;

// Stored on MissionTrip::fact. Classic job rows are 1000 and up. Limit breaks are 2000 and up.
// Subjob rows are 3000 and up. Expansion doors and quests stay above both.
constexpr uint16 kDoorFactBase = 4000;
constexpr uint16 kExFactBase   = 5000;

using errand::kCancelOption;
using errand::kStand;
using errand::kPlayerGap;
using errand::kEventWait;
using errand::kPlayerWait;
using errand::eventArea;
using errand::fighting;
using errand::standUp;
using errand::realPlayerNear;
using errand::sendTalk;
using errand::endCutscene;
using errand::gilOf;
auto checkGap() -> std::chrono::seconds
{
    return std::chrono::seconds(missionCheckSeconds());
}
constexpr auto   kEntryGrace   = std::chrono::seconds(60);
constexpr auto   kLossRest     = std::chrono::seconds(60);
constexpr auto   kLossWindow   = std::chrono::hours(1);
constexpr float  kLastSlot     = 20.0f;
constexpr uint8  kLossCap      = 3; // one try and two retries inside the hour

// The order is the chain. Rank 1 and the abroad walk are prefixes of the rank-6 array.
// The header only holds facts.
// 1-1 through 5-2. Walked only while MISSION_TO_RANK6 is on. The abroad steps stay first.
constexpr ms::FactId kSandyRank6[] = {
    ms::FactId::SandyAccept11,    ms::FactId::SandyFarm11,      ms::FactId::SandyTrade11,     ms::FactId::SandyAccept12,
    ms::FactId::SandyTomb12,      ms::FactId::SandyFarm12,      ms::FactId::SandyTrade12,     ms::FactId::SandyAccept13,
    ms::FactId::SandyArnau13,     ms::FactId::SandyBcnm13,      ms::FactId::SandyDoor13,      ms::FactId::SandyFinish13,
    ms::FactId::SandyAccept21,    ms::FactId::SandyGalai21,     ms::FactId::SandyEqueso21,    ms::FactId::SandyDeauf21,
    ms::FactId::SandyVico21,      ms::FactId::SandyLauri21,     ms::FactId::SandyNarve21,     ms::FactId::SandyRuillont21,
    ms::FactId::SandySwordG21,    ms::FactId::SandySwordE21,    ms::FactId::SandySwordD21,    ms::FactId::SandySwordTrade21,
    ms::FactId::SandyCert21,      ms::FactId::SandyTurnin21,    ms::FactId::SandyAccept23,    ms::FactId::SandyHalver505,
    ms::FactId::SandySavae204,    ms::FactId::SandyMourices448, ms::FactId::SandyPius355,     ms::FactId::SandyGrohm423,
    ms::FactId::SandyGrohm425,    ms::FactId::SandySand,        ms::FactId::SandyOut,         ms::FactId::SandyIn,
    ms::FactId::SandyGravel,      ms::FactId::SandySeam,        ms::FactId::SandyPick,        ms::FactId::SandyMourices462,
    ms::FactId::SandyKupipi242,   ms::FactId::SandyWaitBalgas,  ms::FactId::SandyMourices467, ms::FactId::SandyHeavens42,   ms::FactId::SandyKupipi238,
    ms::FactId::SandyUu42,        ms::FactId::SandyShields,     ms::FactId::SandyMourices457, ms::FactId::SandySavae206,
    ms::FactId::SandyPius28,      ms::FactId::SandyGrohm426,    ms::FactId::SandyWaitWaugh,   ms::FactId::SandySavae207,
    ms::FactId::SandyHalver507,
    ms::FactId::SandyAccept31,    ms::FactId::SandyDoor553,     ms::FactId::SandyDavoi31,     ms::FactId::SandyQuemaricond,
    ms::FactId::SandyDoor554,     ms::FactId::SandyAccept33,    ms::FactId::SandyHalver508,   ms::FactId::SandyHall537,
    ms::FactId::SandyNelcabrit42, ms::FactId::SandyKey33,       ms::FactId::SandyTrade541,    ms::FactId::SandyTalk541,
    ms::FactId::SandyEmbassy39,   ms::FactId::SandyDoor130,     ms::FactId::SandyChamber128,  ms::FactId::SandyAldo152,
    ms::FactId::SandyOptistone,   ms::FactId::SandyOrastone,    ms::FactId::SandyBeadAccept,  ms::FactId::SandyBeadCharm,
    ms::FactId::SandyBeadShell,   ms::FactId::SandyBeadCharmTrade, ms::FactId::SandyBeadShellTrade, ms::FactId::SandyAurastone,
    ms::FactId::SandyChamber60,
    ms::FactId::SandyNelcabrit36, ms::FactId::SandyAccept51,    ms::FactId::SandyHalver533,   ms::FactId::SandyFeiyin,
    ms::FactId::SandyWaitQubia,   ms::FactId::SandyHalver534,   ms::FactId::SandyAccept52,    ms::FactId::SandyHalver546,
    ms::FactId::SandyPrince547,   ms::FactId::SandyThrone6,     ms::FactId::SandyWaitLord,    ms::FactId::SandyThrone7,
    ms::FactId::SandyHalver548,
};

constexpr ms::FactId kBastokRank6[] = {
    ms::FactId::BastokAccept11,   ms::FactId::BastokReport11,   ms::FactId::BastokNaji11,     ms::FactId::BastokAccept12,
    ms::FactId::BastokCid12,      ms::FactId::BastokGeyser12,   ms::FactId::BastokCidDone12,  ms::FactId::BastokAccept13,
    ms::FactId::BastokFarm13,     ms::FactId::BastokTrade13,    ms::FactId::BastokAccept21,   ms::FactId::BastokCid505,
    ms::FactId::BastokFade21,     ms::FactId::BastokCid506,     ms::FactId::BastokAyame21,    ms::FactId::BastokAccept23,
    ms::FactId::BastokNaji713,    ms::FactId::BastokBaraka581,  ms::FactId::BastokMelek48,    ms::FactId::BastokHelaku536,
    ms::FactId::BastokHalver501,  ms::FactId::BastokVatgit,     ms::FactId::BastokHelaku543,  ms::FactId::BastokMelek61,
    ms::FactId::BastokKupipi242,  ms::FactId::BastokWaitBalgas, ms::FactId::BastokMelek66,    ms::FactId::BastokHeavens42,  ms::FactId::BastokKupipi239,
    ms::FactId::BastokGold53,     ms::FactId::BastokUu40,       ms::FactId::BastokKnife,      ms::FactId::BastokKnifeTrade,
    ms::FactId::BastokMelek55,    ms::FactId::BastokHelaku537,  ms::FactId::BastokHalver503,  ms::FactId::BastokWaitHorlais,
    ms::FactId::BastokHelaku545,  ms::FactId::BastokNaji714,
    ms::FactId::BastokAccept31,   ms::FactId::BastokIron715,    ms::FactId::BastokBeadeaux,   ms::FactId::BastokQuadav,
    ms::FactId::BastokPashhow,    ms::FactId::BastokAccept33,   ms::FactId::BastokLucius322,  ms::FactId::BastokGoggehn41,
    ms::FactId::BastokKey33,      ms::FactId::BastokTrade542,   ms::FactId::BastokTalk542,    ms::FactId::BastokEmbassy38,
    ms::FactId::BastokDoor129,    ms::FactId::BastokChamber128, ms::FactId::BastokAldo152,    ms::FactId::BastokOptistone,
    ms::FactId::BastokOrastone,   ms::FactId::BastokBeadAccept, ms::FactId::BastokBeadCharm,  ms::FactId::BastokBeadShell,
    ms::FactId::BastokBeadCharmTrade, ms::FactId::BastokBeadShellTrade, ms::FactId::BastokAurastone, ms::FactId::BastokChamber60,
    ms::FactId::BastokGoggehn35,
    ms::FactId::BastokNaji720,    ms::FactId::BastokFeiyin,     ms::FactId::BastokWaitQubia,  ms::FactId::BastokNaji722,
    ms::FactId::BastokAccept52,   ms::FactId::BastokKarst602,   ms::FactId::BastokThrone6,    ms::FactId::BastokWaitLord,
    ms::FactId::BastokThrone7,    ms::FactId::BastokDoor603,
};

constexpr ms::FactId kWindyRank6[] = {
    ms::FactId::WindyAccept11,    ms::FactId::WindyHakkuru11,   ms::FactId::WindyGate11,      ms::FactId::WindyGizmo11,
    ms::FactId::WindyOrb11,       ms::FactId::WindyAccept12,    ms::FactId::WindyApururu12,   ms::FactId::WindyPore12,
    ms::FactId::WindyPlace12,     ms::FactId::WindyStar12,      ms::FactId::WindyCollect12,   ms::FactId::WindyZone12,
    ms::FactId::WindyDone12,      ms::FactId::WindyAccept13,    ms::FactId::WindyLeepe13,     ms::FactId::WindyFood13,
    ms::FactId::WindyDrink13,     ms::FactId::WindyRoof13,      ms::FactId::WindyFinish13,    ms::FactId::WindyAccept21,
    ms::FactId::WindyTosuka160,   ms::FactId::WindyNanaa165,    ms::FactId::WindyRock21,      ms::FactId::WindyNanaa169,
    ms::FactId::WindyDoor5ca,     ms::FactId::WindyDoor6n2,     ms::FactId::WindyTosuka168,   ms::FactId::WindyAccept23,
    ms::FactId::WindyKupipi95,    ms::FactId::WindyPatt254,     ms::FactId::WindyHeruze582,   ms::FactId::WindyPius355,
    ms::FactId::WindyGrohm423,    ms::FactId::WindyGrohm425,    ms::FactId::WindySand,        ms::FactId::WindyOut,
    ms::FactId::WindyIn,          ms::FactId::WindyGravel,      ms::FactId::WindySeam,        ms::FactId::WindyPick,
    ms::FactId::WindyKasaroro547, ms::FactId::WindyHalver504,   ms::FactId::WindyWaitHorlais, ms::FactId::WindyKasaroro551,
    ms::FactId::WindyKasaroro546, ms::FactId::WindyHalver502,   ms::FactId::WindyVatgit,      ms::FactId::WindyKasaroro550,
    ms::FactId::WindyPatt256,     ms::FactId::WindyPius28,      ms::FactId::WindyGrohm426,    ms::FactId::WindyWaitWaugh,
    ms::FactId::WindyPatt257,     ms::FactId::WindyKupipi101,
    ms::FactId::WindyAccept31,    ms::FactId::WindyKupipi103,   ms::FactId::WindyRhy107,      ms::FactId::WindyHakkuru147,
    ms::FactId::WindyTrap,        ms::FactId::WindyRhy114,      ms::FactId::WindyAccept33,    ms::FactId::WindyChambers153,
    ms::FactId::WindyPakh43,      ms::FactId::WindyKey33,       ms::FactId::WindyTrade540,    ms::FactId::WindyTalk540,
    ms::FactId::WindyPakh141,     ms::FactId::WindyEmbassy40,   ms::FactId::WindyDoor131,     ms::FactId::WindyChamber128,
    ms::FactId::WindyAldo152,     ms::FactId::WindyOptistone,   ms::FactId::WindyOrastone,    ms::FactId::WindyBeadAccept,  ms::FactId::WindyBeadCharm,
    ms::FactId::WindyBeadShell,   ms::FactId::WindyBeadCharmTrade, ms::FactId::WindyBeadShellTrade, ms::FactId::WindyAurastone,
    ms::FactId::WindyChamber60,   ms::FactId::WindyPakh37,      ms::FactId::WindySeal166,     ms::FactId::WindySeal190,
    ms::FactId::WindyFeiyin,      ms::FactId::WindyWaitQubia,   ms::FactId::WindySeal192,     ms::FactId::WindyAccept52,
    ms::FactId::WindySummons214,  ms::FactId::WindyThrone6,     ms::FactId::WindyWaitLord,    ms::FactId::WindyThrone7,
    ms::FactId::WindyReturn215,   ms::FactId::WindySeal216,
};

// Cuts into the rank-6 chains. Rank 1 ends on the 1-3 finish. Abroad ends on the 2-3 turn-in.
constexpr std::size_t kSandyRank1N   = 12; // SandyFinish13
constexpr std::size_t kSandyAbroadN  = 54; // SandyHalver507
constexpr std::size_t kBastokRank1N  = 10; // BastokTrade13
constexpr std::size_t kBastokAbroadN = 39; // BastokNaji714
constexpr std::size_t kWindyRank1N   = 19; // WindyFinish13
constexpr std::size_t kWindyAbroadN  = 54; // WindyKupipi101

static_assert(kSandyRank6[kSandyRank1N - 1] == ms::FactId::SandyFinish13);
static_assert(kSandyRank6[kSandyAbroadN - 1] == ms::FactId::SandyHalver507);
static_assert(kBastokRank6[kBastokRank1N - 1] == ms::FactId::BastokTrade13);
static_assert(kBastokRank6[kBastokAbroadN - 1] == ms::FactId::BastokNaji714);
static_assert(kWindyRank6[kWindyRank1N - 1] == ms::FactId::WindyFinish13);
static_assert(kWindyRank6[kWindyAbroadN - 1] == ms::FactId::WindyKupipi101);

enum class Step : uint8
{
    Moving  = 1,
    Arrived = 2,
    Stopped = 3,
};

auto nationId(const CCharEntity* PChar) -> uint8
{
    return static_cast<uint8>(PChar->profile.nation);
}

auto nationWord(const uint8 nation) -> const char*
{
    switch (nation)
    {
        case 0: return "sandoria";
        case 1: return "bastok";
        case 2: return "windurst";
        default: return "sandoria";
    }
}

// Horlais, Waughroon, Balgas, Throne Room, Qu'Bia. Ghelsba is a normal zone and is not here.
auto battlefieldMap(const xi::ZoneId zone) -> bool
{
    switch (static_cast<uint16>(zone))
    {
        case 139:
        case 144:
        case 146:
        case 165:
        case 206:
            return true;
        default:
            return false;
    }
}

auto spotAt(const float x, const float y, const float z) -> position_t
{
    return position_t{ x, y, z, 0, 0 };
}

auto zoning(const CCharEntity* PChar) -> bool
{
    return PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
}

auto usable(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && PChar->loc.zone != nullptr && !PChar->isDead() && !zoning(PChar) && PChar->status == xi::Status::Normal && !PChar->inMogHouse();
}

// QUEST_FIGHT_FIX: the park rows (bounded, erased at logout) and the hourly census (bot_quest_fight.h).
auto questFightBook() -> questfight::Book&
{
    static questfight::Book book;
    return book;
}

// Other PCs in the party or alliance, alive or KO'd. Trusts are not PCs; a party of one PC is solo for QUEST_FIGHT_FIX.
auto otherPcs(const CCharEntity* PChar) -> int
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return 0;
    }
    int  count = 0;
    auto add   = [&](const CParty* party)
    {
        for (const auto* member : party->members)
        {
            if (member != nullptr && member != PChar && member->objtype == TYPE_PC) // a KO'd real player is still a party
            {
                ++count;
            }
        }
    };
    if (PChar->PParty->m_PAlliance != nullptr)
    {
        for (const auto* party : PChar->PParty->m_PAlliance->partyList)
        {
            if (party != nullptr)
            {
                add(party);
            }
        }
        return count;
    }
    add(PChar->PParty);
    return count;
}

// One line an hour while the switch is on, from whichever bot's mission tick looks first after the hour.
void questFightCensusTick(const timer::time_point tick)
{
    static timer::time_point start{};
    if (!questFightFixOn())
    {
        start = {};
        return;
    }
    if (start == timer::time_point{})
    {
        start = tick;
        return;
    }
    if (tick - start < std::chrono::hours(1))
    {
        return;
    }
    auto& book = questFightBook();
    ShowInfoFmt("bots: {}", questfight::censusText(book.count));
    book.count = {};
    start      = tick;
}

void dropFocus(Bot& bot)
{
    // A wounds farm that ends here still clears the want and the marker. dropFocus alone used to zero
    // farmItem and leave both, so the next stop of a craft farm of 534 looked like the quest.
    if (bot.woundsFarm)
    {
        endWoundsFarm(bot, timer::now(), "dropped");
    }
    bot.focusTarget = 0;
    bot.farmItem    = 0;
    bot.farmGoal    = 0;
}

// The fight a quest group or a trust call started. One line, then the trusts are released on a later tick.
void noteQuestGroupEnd(Bot& bot, const questgroup::GroupEnd end, const std::string_view why)
{
    if (bot.questAttempt == 0)
    {
        return;
    }
    std::string names;
    if (bot.questAttempt >= 2)
    {
        for (uint8 i = 0; i < bot.trustListN && i < 5; ++i)
        {
            const char* name = trustpick::nameOf(bot.trustList[i]);
            if (name == nullptr)
            {
                continue;
            }
            if (!names.empty())
            {
                names += ", ";
            }
            names += name;
        }
    }
    std::string trusts;
    if (!names.empty())
    {
        trusts = " trusts ";
        trusts += names;
    }
    ShowInfoFmt("bots: {} quest group: {} {} {} ({}){}", bot.name, nationWord(bot.questAttemptNation), bot.questAttemptMission,
                questgroup::groupEndWord(end), why, trusts);
    if (questFightFixOn())
    {
        auto& count = questFightBook().count;
        if (end == questgroup::GroupEnd::Won)
        {
            ++count.won;
        }
        else if (end == questgroup::GroupEnd::Lost)
        {
            ++count.lost;
        }
        else
        {
            ++count.gaveUp;
        }
    }
    bot.questAttempt        = 0;
    bot.questAttemptNation  = 0;
    bot.questAttemptMission = 0;
    bot.questAttemptFact    = 0xFFFF;
    bot.trustListN          = 0;
    bot.trustListAt         = 0;
    bot.trustTried          = false;
    bot.trustSaid           = false;
    bot.trustRelease        = true;
}

void markQuestAttempt(Bot& bot, const uint8 nation, const uint16 mission, const uint16 fact, const bool trusts)
{
    if (bot.questAttempt == 0 && questFightFixOn())
    {
        ++questFightBook().count.started;
    }
    if (trusts)
    {
        if (bot.questAttempt == 1)
        {
            bot.questAttempt = 3;
        }
        else if (bot.questAttempt == 0)
        {
            bot.questAttempt = 2;
        }
    }
    else if (bot.questAttempt == 0)
    {
        bot.questAttempt = 1;
    }
    else if (bot.questAttempt == 2)
    {
        bot.questAttempt = 3;
    }
    bot.questAttemptNation  = nation;
    bot.questAttemptMission = mission;
    bot.questAttemptFact    = fact;
}

// The client's Release: talk to the trust. The server drops it a couple of seconds later.
void releaseQuestTrusts(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    for (auto* trust : PChar->PTrusts)
    {
        if (trust != nullptr && !trust->released())
        {
            sendTalk(bot, packets, trust->id, trust->targid);
        }
    }
}

void dropTrip(Bot& bot)
{
    // The Horlais door clock belongs to the limit-break trip. A drop (the leader left the
    // field, the goal changed, a homepoint) has to start the next wait from zero. Leaving
    // the old timestamp makes the next wait look already expired.
    if (bot.questAttempt != 0)
    {
        noteQuestGroupEnd(bot, questgroup::GroupEnd::GaveUp, "trip dropped");
    }
    if (bot.mission && bot.mission->lb)
    {
        bot.lbDoorAt = {};
    }
    endRoute(bot.charId, arbiter::PlanKind::Mission);
    dropFocus(bot);
    bot.mission.reset();
    bot.trustTried  = false;
    bot.trustListN  = 0;
    bot.trustListAt = 0;
    bot.trustSaid   = false;
}

// A failed Walk, Farm, or Bcnm step waits 5, 10, 20, then 40 minutes. Follow and rank keep the short gap.
// The line is one per failure. missionNext stops the step being started again on the next tick.
void armMissionWait(Bot& bot, const timer::time_point tick)
{
    // A hop-cap failure stores the hop-window expiry before this runs. Do not pull that clock back to the short gap.
    const auto extend = [&](timer::time_point& slot, const timer::time_point until)
    {
        if (slot < until)
        {
            slot = until;
        }
    };
    const auto waited = [&](const timer::time_point slot) -> int64
    {
        if (slot <= tick)
        {
            return 0;
        }
        return std::chrono::duration_cast<std::chrono::seconds>(slot - tick).count();
    };
    // An artifact stop waits on afNext only, on the same 5/10/20/40 ladder as a nation step.
    // missionNext would hold the nation walk, and the short job-quest gap would retry a hard fight too soon.
    if (bot.mission && bot.mission->af)
    {
        const auto fact = bot.mission->fact;
        if (bot.afFails > 0 && bot.afFailFact == fact)
        {
            bot.afFails = std::min<uint8>(static_cast<uint8>(bot.afFails + 1), 4);
        }
        else
        {
            bot.afFails    = 1;
            bot.afFailFact = fact;
        }
        static constexpr uint8 kWaitMin[] = { 5, 10, 20, 40 };
        const auto             minutes    = kWaitMin[bot.afFails - 1];
        const auto             own        = tick + std::chrono::minutes(minutes);
        extend(bot.afNext, own);
        // Only a 5/10/20/40 wait is a ladder. A longer hop window already on afNext stays, and a gate must not clear it.
        bot.afLadder = bot.afNext <= tick + std::chrono::minutes(40);
        if (bot.afNext <= own)
        {
            ShowInfoFmt("bots: {} backoff {} minutes before this mission step", bot.name, minutes);
            return;
        }
        ShowInfoFmt("bots: {} backoff {} seconds before this mission step", bot.name, waited(bot.afNext));
        return;
    }
    // A subjob stop waits on subjobNext only. missionNext would also hold the nation walk.
    if (bot.mission && bot.mission->subjob)
    {
        const auto own = tick + checkGap();
        extend(bot.subjobNext, own);
        const auto seconds = waited(bot.subjobNext);
        ShowInfoFmt("bots: {} backoff {} seconds before this mission step", bot.name, seconds > 0 ? seconds : static_cast<int64>(missionCheckSeconds()));
        return;
    }
    if (bot.mission && (bot.mission->job || bot.mission->lb))
    {
        // A limit break has its own hour on the planner. This gap only keeps the next tick from restarting the step.
        const auto own = tick + checkGap();
        extend(bot.missionNext, own);
        if (bot.mission->job)
        {
            extend(bot.jobNext, own);
        }
        const auto seconds = waited(bot.missionNext);
        ShowInfoFmt("bots: {} backoff {} seconds before this mission step", bot.name, seconds > 0 ? seconds : static_cast<int64>(missionCheckSeconds()));
        return;
    }
    const bool step = moveMissionsOn() && bot.mission && !bot.mission->rank && bot.mission->act != MissionAct::Follow;
    if (!step)
    {
        // Rank, follow, and a switch that is off keep the short gap. The line was only on the long wait,
        // so a stop on those trips never printed and the backoff looked like it had not run.
        const auto own = tick + checkGap();
        extend(bot.missionNext, own);
        const auto seconds = waited(bot.missionNext);
        ShowInfoFmt("bots: {} backoff {} seconds before this mission step", bot.name, seconds > 0 ? seconds : static_cast<int64>(missionCheckSeconds()));
        return;
    }
    const auto nation  = bot.mission->nation;
    const auto mission = bot.mission->mission;
    const auto fact    = bot.mission->fact;
    if (bot.missionFails > 0 && bot.missionFailNation == nation && bot.missionFailStep == mission && bot.missionFailFact == fact)
    {
        bot.missionFails = std::min<uint8>(static_cast<uint8>(bot.missionFails + 1), 4);
    }
    else
    {
        bot.missionFails      = 1;
        bot.missionFailNation = nation;
        bot.missionFailStep   = mission;
        bot.missionFailFact   = fact;
    }
    static constexpr uint8 kWaitMin[] = { 5, 10, 20, 40 };
    const auto             minutes    = kWaitMin[bot.missionFails - 1];
    const auto             own        = tick + std::chrono::minutes(minutes);
    if (bot.missionNext < own)
    {
        bot.missionNext = own;
        ShowInfoFmt("bots: {} backoff {} minutes before this mission step", bot.name, minutes);
        return;
    }
    ShowInfoFmt("bots: {} backoff {} seconds before this mission step", bot.name, waited(bot.missionNext));
}

// JOBQUEST_NOPATH_FIX (bot_job_nopath.h). Main thread only.
auto jobNopathBook() -> jobnopath::Book&
{
    static jobnopath::Book book;
    return book;
}

auto jobNopathMs(const timer::time_point tick) -> std::int64_t
{
    return static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(tick.time_since_epoch()).count());
}

auto jobName(uint8 job) -> const char*;

// JOBQUEST_NOPATH_FIX: a job-quest step that stopped "no path". The step waits on the per-(bot, step) ladder instead
// of the 30 s gap, and a missing pass, permit or ticket the route named parks that unlock 6 h for this bot.
// FAMCAP: a "cutscene N unknown" stop waits on the same ladder under its own key (jobnopath::cutsceneKey) and parks nothing.
void stopJobNoPath(Bot& bot, const timer::time_point tick, const bool cutscene)
{
    auto&      book  = jobNopathBook();
    const auto nowMs = jobNopathMs(tick);
    auto&      row   = book.bots[bot.charId];
    const auto job   = row.job; // 0: the licence walk
    // Outlives `what`, which points into it.
    std::string need;
    if (!cutscene)
    {
        need = std::move(row.need);
        row.need.clear();
    }
    const auto what = jobnopath::missingFrom(need);
    if (!what.empty() && job != 0 && jobnopath::park(book, bot.charId, job, what, nowMs))
    {
        ShowInfoFmt("bots: {} unlock {} parked {} h: needs {}", bot.name, jobName(job), jobnopath::parkMs(what) / 3'600'000, what);
    }
    const auto key    = cutscene ? jobnopath::cutsceneKey(bot.mission->fact) : bot.mission->fact;
    const auto gapMs  = static_cast<std::int64_t>(std::chrono::milliseconds(checkGap()).count());
    const auto waits  = jobnopath::stopWaits(book, bot.charId, key, job == 0, what, gapMs);
    const auto own    = tick + std::chrono::milliseconds(waits.jobMs);
    if (bot.jobNext < own)
    {
        bot.jobNext = own;
    }
    // missionNext keeps the short gap: it holds the nation walk too, and only has to stop the next tick restarting.
    if (bot.missionNext < tick + checkGap())
    {
        bot.missionNext = tick + checkGap();
    }
    auto seconds = std::chrono::duration_cast<std::chrono::seconds>(bot.jobNext - tick).count();
    if (waits.licenceMs > 0)
    {
        holdLicence(bot.charId, tick + std::chrono::milliseconds(waits.licenceMs));
        seconds = waits.licenceMs / 1000;
    }
    ShowInfoFmt("bots: {} backoff {} seconds before this mission step", bot.name, seconds);
}

void stopTrip(Bot& bot, const timer::time_point tick, const std::string_view why)
{
    if (bot.questAttempt != 0)
    {
        noteQuestGroupEnd(bot, questgroup::GroupEnd::GaveUp, why);
    }
    if (bot.mission && bot.mission->lb)
    {
        bot.lbStop = std::string(why);
    }
    const char* what = "mission";
    if (bot.mission && bot.mission->af)
    {
        what = "artifact";
    }
    else if (bot.mission && bot.mission->lb)
    {
        what = "limit break";
    }
    else if (bot.mission && bot.mission->job)
    {
        what = "job quest";
    }
    else if (bot.mission && bot.mission->subjob)
    {
        what = "subjob quest";
    }
    ShowInfoFmt("bots: {} {} stopped: {}", bot.name, what, why);
    const bool cutscene = jobnopath::cutsceneStop(why);
    if (jobquestNopathFixOn() && (why == "no path" || cutscene) && bot.mission && bot.mission->job && !bot.mission->lb && !bot.mission->af &&
        !bot.mission->subjob)
    {
        stopJobNoPath(bot, tick, cutscene);
    }
    else
    {
        armMissionWait(bot, tick);
        // MISSION_TURNIN_FIRST: a stopped nation trip (a farm park is already on missionNext) is a failure, not a start delay.
        if (bot.mission && !bot.mission->job && !bot.mission->subjob && !bot.mission->lb && !bot.mission->af)
        {
            bot.missionFailUntil = bot.missionNext;
        }
    }
    dropTrip(bot);
}

void backoff(Bot& bot, const timer::time_point tick)
{
    // A real player at the NPC. walkLimit would otherwise call this "no path".
    if (bot.mission && bot.mission->lb && bot.lbStop.empty())
    {
        bot.lbStop = "player";
    }
    // An artifact trip waits on its own clock. missionNext would hold the nation walk,
    // and leaving afNext unset would walk back onto that player on the next tick.
    if (bot.mission && bot.mission->af)
    {
        const auto own = tick + checkGap();
        if (bot.afNext < own)
        {
            bot.afNext = own;
        }
    }
    else
    {
        bot.missionNext = tick + checkGap();
    }
    dropTrip(bot);
    ShowInfoFmt("bots: {} backoff {} seconds before this mission step", bot.name, missionCheckSeconds());
}

auto missionLog(const CCharEntity* PChar, const uint8 nation) -> const missionlog_t&
{
    return PChar->m_missionLog[nation];
}

auto missionStatus(const CCharEntity* PChar, const uint8 nation) -> uint32
{
    const auto& log = missionLog(PChar, nation);
    return (static_cast<uint32>(log.statusUpper) << 16) | log.statusLower;
}

auto inventoryCount(CCharEntity* PChar, const uint16 itemId) -> uint32
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr || itemId == 0)
    {
        return 0;
    }
    uint32 total = 0;
    for (const auto slot : bag->SearchItems(itemId))
    {
        if (const auto* item = bag->GetItem(slot); item != nullptr)
        {
            total += item->getQuantity();
        }
    }
    return total;
}

auto holding(CCharEntity* PChar, const ms::Fact& fact) -> bool
{
    if (fact.nItems == 0)
    {
        return false;
    }
    for (uint8 i = 0; i < fact.nItems; ++i)
    {
        if (inventoryCount(PChar, fact.items[i]) < fact.counts[i])
        {
            return false;
        }
    }
    return true;
}

auto hasKi(const CCharEntity* PChar, const uint16 id) -> bool
{
    return id != 0 && charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(id));
}

auto missingDoorKeys(CCharEntity* PChar) -> std::string
{
    std::string text;
    auto        add = [&](uint16 id, const char* name) {
        if (hasKi(PChar, id))
        {
            return;
        }
        if (!text.empty())
        {
            text += ", ";
        }
        text += name;
    };
    add(ms::kKiBell, "Silver Bell");
    add(ms::kKiRosary, "Coruscant Rosary");
    add(ms::kKiNecklace, "Black Matinee Necklace");
    return text;
}

auto charVar(const CCharEntity* PChar, const ms::Fact& fact) -> int32
{
    if (fact.var == nullptr)
    {
        return 0;
    }
    return PChar->getCharVar(fmt::format("Mission[{}][{}]{}", fact.nation, fact.mission, fact.var));
}

// Defined with the rank-point tables. ready() asks it whether a 2-1 or 2-3 accept has its bar.
auto pointsFor(uint8 rank, uint16 crystals) -> uint16;

auto plainVar(const CCharEntity* PChar, const char* name) -> int32
{
    return PChar != nullptr ? PChar->getCharVar(name) : 0;
}

// Palborough refiner. The levers and the lid only move when the matching bin is the one with ore.
auto gateOpen(CCharEntity* PChar, const ms::Fact& fact) -> bool
{
    if (fact.gate == 0)
    {
        return true;
    }
    const auto input  = plainVar(PChar, "refiner_input");
    const auto output = plainVar(PChar, "refiner_output");
    const bool empty  = input == 0 && output == 0;
    switch (fact.gate)
    {
        case 1: return output > 0;
        case 2: return input > 0 && output == 0;
        case 3: return holding(PChar, fact) && empty;
        case 4: return holding(PChar, fact) && inventoryCount(PChar, ms::kItemGravel) == 0 && empty;
        case 5: return inventoryCount(PChar, ms::kItemPick) == 0 && inventoryCount(PChar, ms::kItemGravel) == 0 && empty;
        case 6: // even Vanadiel day is checked at the Oztroja handle, so the step stays current
        case 7: // the Qulun key items are checked before the walk, so the step stays current
            return true;
        case 8: // Mysteries of Beadeaux I is still available. The Silver Bell is needKi.
            return missionBeadeauxOn() && charutils::getQuestStatus(PChar, ms::kQuestJeuno, ms::kQuestBead1) == 0;
        case 9: // Mysteries of Beadeaux I is accepted. The charm camp and its trade.
            return missionBeadeauxOn() && charutils::getQuestStatus(PChar, ms::kQuestJeuno, ms::kQuestBead1) == 1;
        case 10: // Mysteries of Beadeaux II is accepted. The augury shell camp and its trade.
            return missionBeadeauxOn() && charutils::getQuestStatus(PChar, ms::kQuestJeuno, ms::kQuestBead2) == 1;
        default: return false;
    }
}

auto heldCrystal(CCharEntity* PChar) -> uint16
{
    for (uint16 id = 4096; id <= 4103; ++id)
    {
        if (inventoryCount(PChar, id) > 0)
        {
            return id;
        }
    }
    return 0;
}

auto fightStep(const ms::Kind kind) -> bool
{
    if (kind == ms::Kind::Wait && missionBcnmOn())
    {
        return true;
    }
    return kind == ms::Kind::Farm || kind == ms::Kind::Bcnm || kind == ms::Kind::Nm || kind == ms::Kind::Slay;
}

auto ready(CCharEntity* PChar, const ms::Fact& fact) -> bool
{
    if (fact.nation >= 3 || fact.mission >= 64)
    {
        return false;
    }
    const auto& log = missionLog(PChar, fact.nation);
    if (fact.whenNone != 0)
    {
        if (log.current != ms::kMissionNone || log.complete[fact.mission])
        {
            return false;
        }
        for (uint8 i = 0; i < fact.mission; ++i)
        {
            // 2-2 and 3-2 are optional. Requiring them would leave 2-3 unstarted forever.
            if (i == 4 || i == 11)
            {
                continue;
            }
            if (!log.complete[i])
            {
                return false;
            }
        }
        // The rank that offers the mission must already hold the bar. A higher rank skips the points.
        // Magicite and 5-1 are offered only at that rank exactly.
        struct Need
        {
            uint8  mission;
            uint8  rank;
            uint16 crystals;
        };
        constexpr Need kAccept[] = {
            { 3, 2, 9 }, { 5, 2, 42 }, { 10, 3, 12 }, { 12, 3, 48 }, { 13, 4, 36 }, { 14, 5, 0 }, { 15, 5, 44 },
        };
        for (const auto& row : kAccept)
        {
            if (row.mission != fact.mission)
            {
                continue;
            }
            const auto rank  = PChar->profile.rank[fact.nation];
            const bool exact = fact.mission == 13 || fact.mission == 14;
            if (exact ? rank != row.rank : rank < row.rank)
            {
                return false;
            }
            if (rank == row.rank && row.crystals != 0 && PChar->profile.rankpoints < pointsFor(rank, row.crystals))
            {
                return false;
            }
        }
    }
    else if (log.current != fact.mission)
    {
        return false;
    }

    const auto status = missionStatus(PChar, fact.nation);
    if (fact.statusEq != 255 && status != fact.statusEq)
    {
        return false;
    }
    if (fact.statusLt != 0 && status >= fact.statusLt)
    {
        return false;
    }
    if (fact.statusGe != 0 && status < fact.statusGe)
    {
        return false;
    }
    // The audience chamber takes the three stones together. One missing stone is not this step.
    if (fact.csid == 60 && fact.mission == 13 &&
        (!hasKi(PChar, ms::kKiOpti) || !hasKi(PChar, ms::kKiAura) || !hasKi(PChar, ms::kKiOra)))
    {
        return false;
    }
    if (fact.needKi != 0 && !hasKi(PChar, fact.needKi))
    {
        return false;
    }
    if (fact.lackKi != 0 && hasKi(PChar, fact.lackKi))
    {
        return false;
    }
    if (fact.lackKi2 != 0 && hasKi(PChar, fact.lackKi2))
    {
        return false;
    }
    if (fact.var != nullptr)
    {
        const auto value = charVar(PChar, fact);
        if (fact.varEq >= 0 && value != fact.varEq)
        {
            return false;
        }
        if (fact.varLt >= 0 && value >= fact.varLt)
        {
            return false;
        }
    }
    if (!gateOpen(PChar, fact))
    {
        return false;
    }
    if ((fact.kind == ms::Kind::Farm || fact.kind == ms::Kind::Nm) && holding(PChar, fact))
    {
        return false;
    }
    if (fact.kind == ms::Kind::Crystal && (holding(PChar, fact) || heldCrystal(PChar) == 0))
    {
        return false;
    }
    const bool turnIn = fact.nItems > 0 && fact.fork == 0 && (fact.kind == ms::Kind::GuardTrade || fact.kind == ms::Kind::Npc);
    if (turnIn && !holding(PChar, fact))
    {
        return false;
    }
    return true;
}

auto chainFor(const uint8 nation) -> std::pair<const ms::FactId*, std::size_t>
{
    const ms::FactId* ids = nullptr;
    std::size_t       rank1  = 0;
    std::size_t       abroad = 0;
    std::size_t       all    = 0;
    switch (nation)
    {
        case 0:
            ids    = kSandyRank6;
            rank1  = kSandyRank1N;
            abroad = kSandyAbroadN;
            all    = std::size(kSandyRank6);
            break;
        case 1:
            ids    = kBastokRank6;
            rank1  = kBastokRank1N;
            abroad = kBastokAbroadN;
            all    = std::size(kBastokRank6);
            break;
        case 2:
            ids    = kWindyRank6;
            rank1  = kWindyRank1N;
            abroad = kWindyAbroadN;
            all    = std::size(kWindyRank6);
            break;
        default:
            return { nullptr, 0 };
    }
    if (missionToRank6On())
    {
        return { ids, all };
    }
    if (missionAbroadOn())
    {
        return { ids, abroad };
    }
    return { ids, rank1 };
}

// Lower is sooner. Holding the item beats standing in its zone, which beats a loaded zone.
auto legScore(CCharEntity* PChar, const ms::Fact& fact) -> int
{
    const auto zone   = static_cast<xi::ZoneId>(fact.hintZone != 0 ? fact.hintZone : fact.zone);
    const bool here   = PChar->getZone() == zone;
    const bool loaded = zoneLocal(zone);
    const bool fight  = fact.nItems == 0;
    if (!fight && holding(PChar, fact))
    {
        return 0;
    }
    if (here)
    {
        return 1;
    }
    if (fight)
    {
        return loaded ? 2 : 6;
    }
    return loaded ? 3 : 9;
}

auto factAt(const ms::FactId id) -> const ms::Fact&
{
    return ms::kFacts[static_cast<std::size_t>(id)];
}

// True when a Beadeaux step (gate 8-10) sits earlier in this nation's chain than fact.
// A miss has no step, so every bead step in the chain counts: it is before the end.
auto beadBeforeFact(const uint8 nation, const ms::Fact* fact) -> bool
{
    const auto [chain, count] = chainFor(nation);
    if (chain == nullptr)
    {
        return false;
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& row = factAt(chain[i]);
        if (fact != nullptr && &row == fact)
        {
            return false;
        }
        if (row.gate >= 8 && row.gate <= 10)
        {
            return true;
        }
    }
    return false;
}

auto nextFactRaw(CCharEntity* PChar, const uint8 nation) -> const ms::Fact*
{
    const auto [chain, count] = chainFor(nation);
    if (chain == nullptr)
    {
        return nullptr;
    }
    const ms::Fact* best      = nullptr;
    int             bestScore = 100;
    uint8           group     = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& fact = factAt(chain[i]);
        if (!ready(PChar, fact))
        {
            continue;
        }
        if (fact.fork == 0)
        {
            return best != nullptr ? best : &fact;
        }
        if (best != nullptr && fact.fork != group)
        {
            return best;
        }
        const auto score = legScore(PChar, fact);
        if (best == nullptr || score < bestScore)
        {
            best      = &fact;
            bestScore = score;
            group     = fact.fork;
        }
    }
    return best;
}

auto subjobFacts() -> const std::vector<ms::Fact>&;

auto factIndex(const ms::Fact* fact) -> uint16
{
    if (fact == nullptr)
    {
        return 0xFFFF;
    }
    if (fact == jobRainbow())
    {
        return 900;
    }
    for (std::size_t i = 0; i < std::size(ms::kFacts); ++i)
    {
        if (fact == &ms::kFacts[i])
        {
            return static_cast<uint16>(i);
        }
    }
    const auto& rows = jobFactRows();
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        if (fact == &rows[i])
        {
            return static_cast<uint16>(1000 + i);
        }
    }
    const auto& doors = doorFactRows();
    for (std::size_t i = 0; i < doors.size(); ++i)
    {
        if (fact == &doors[i])
        {
            return static_cast<uint16>(kDoorFactBase + i);
        }
    }
    const auto& exRows = exFactRows();
    for (std::size_t i = 0; i < exRows.size(); ++i)
    {
        if (fact == &exRows[i])
        {
            return static_cast<uint16>(kExFactBase + i);
        }
    }
    const auto& sub = subjobFacts();
    for (std::size_t i = 0; i < sub.size(); ++i)
    {
        if (fact == &sub[i])
        {
            return static_cast<uint16>(3000 + i); // subjob rows. Limit-break rows are 2000 and up.
        }
    }
    for (std::size_t i = 0; i < kLbFactCount; ++i)
    {
        if (fact == lbFactAt(i))
        {
            return static_cast<uint16>(2000 + i);
        }
    }
    if (const auto af = afFactIndex(fact); af != 0xFFFF)
    {
        return af;
    }
    return 0xFFFF;
}

// The chain walk reads char vars. A zone change loads a new character and would do that again
// every tick. Same mission and status: reuse the answer until MISSION_CHECK_SECONDS.
// Beadeaux also moves on the two quest bits and the charm and shell counts. A step with no
// earlier bead step does not read them on a hit. A later step, a miss, or a bead step
// rechecks them every couple of seconds.
auto nextFact(CCharEntity* PChar, const uint8 nation) -> const ms::Fact*
{
    struct Slot
    {
        uint16            current{ 65535 };
        uint8             nation{ 255 };
        uint32            status{ 0xFFFFFFFFu };
        uint16            fact{ 0xFFFF };
        bool              none{ true };
        timer::time_point at{};
        uint8             bead1{ 255 };
        uint8             bead2{ 255 };
        uint32            charm{ 0xFFFFFFFFu };
        uint32            shell{ 0xFFFFFFFFu };
        uint8             gate{ 0 };
        bool              beadBefore{ false };
        timer::time_point beadsAt{};
    };
    static std::map<uint32, Slot> slots;
    if (PChar == nullptr)
    {
        return nullptr;
    }
    const auto cur    = missionLog(PChar, nation).current;
    const auto status = missionStatus(PChar, nation);
    const auto now    = timer::now();
    // A character who has not asked again inside the hold is gone. Drop that slot so the map
    // stays the recent callers, not everyone who has ever had a mission step.
    static timer::time_point swept;
    if (swept == timer::time_point{} || now >= swept + checkGap())
    {
        swept          = now;
        const auto gap = checkGap();
        for (auto it = slots.begin(); it != slots.end();)
        {
            if (it->second.at == timer::time_point{} || now >= it->second.at + gap)
            {
                it = slots.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    auto&      slot   = slots[PChar->id];
    const bool timed  = slot.at != timer::time_point{} && now < slot.at + checkGap() && slot.nation == nation && slot.current == cur && slot.status == status;
    const auto cached = [&]() -> const ms::Fact*
    {
        if (slot.none || slot.fact >= std::size(ms::kFacts))
        {
            return nullptr;
        }
        return &ms::kFacts[slot.fact];
    };
    // No earlier bead step: the quest bits and the charm and shell counts cannot change the answer.
    // A later step, or no step, can become a bead step, so those still recheck every couple of seconds.
    if (timed && slot.gate < 8 && !slot.beadBefore)
    {
        return cached();
    }
    if (timed && slot.beadsAt != timer::time_point{} && now < slot.beadsAt + std::chrono::seconds(2))
    {
        return cached();
    }
    const auto bead1 = charutils::getQuestStatus(PChar, ms::kQuestJeuno, ms::kQuestBead1);
    const auto bead2 = charutils::getQuestStatus(PChar, ms::kQuestJeuno, ms::kQuestBead2);
    const auto charm = inventoryCount(PChar, ms::kItemCharm);
    const auto shell = inventoryCount(PChar, ms::kItemShell);
    if (timed && slot.bead1 == bead1 && slot.bead2 == bead2 && slot.charm == charm && slot.shell == shell)
    {
        slot.beadsAt = now;
        return cached();
    }
    const auto* fact = nextFactRaw(PChar, nation);
    slot.at          = now;
    slot.nation      = nation;
    slot.current     = cur;
    slot.status      = status;
    slot.bead1       = bead1;
    slot.bead2       = bead2;
    slot.charm       = charm;
    slot.shell       = shell;
    slot.gate        = fact != nullptr ? fact->gate : static_cast<uint8>(0);
    slot.beadBefore  = beadBeforeFact(nation, fact);
    slot.beadsAt     = now;
    slot.none        = fact == nullptr;
    slot.fact        = factIndex(fact);
    return fact;
}

auto missingItem(CCharEntity* PChar, const ms::Fact& fact) -> uint16
{
    for (uint8 i = 0; i < fact.nItems; ++i)
    {
        if (inventoryCount(PChar, fact.items[i]) < fact.counts[i])
        {
            return fact.items[i];
        }
    }
    return 0;
}

auto missionDrop(const uint16 id) -> bool
{
    if (missionBeadeauxOn() && (id == ms::kItemCharm || id == ms::kItemShell))
    {
        return true;
    }
    return id == ms::kItemAxe || id == ms::kItemScales || id == ms::kItemFetichHead || id == ms::kItemFetichTorso || id == ms::kItemFetichArms ||
           id == ms::kItemFetichLegs || id == ms::kItemShield || id == ms::kItemKnife || id == ms::kItemKey;
}

// How many more of itemId a current Farm or Nm fact still wants. 0 when this character does not need it.
// Gates 8-10 also require that quest to be open, so a character who never accepted it does not lot
// a charm or a shell they cannot trade.
auto missionNeed(CCharEntity* PChar, const uint16 itemId) -> uint8
{
    const auto nation = nationId(PChar);
    if (nation > 2 || itemId == 0)
    {
        return 0;
    }
    const auto current = missionLog(PChar, nation).current;
    if (current == ms::kMissionNone)
    {
        return 0;
    }
    const auto have           = inventoryCount(PChar, itemId);
    const auto [chain, count] = chainFor(nation);
    uint8      need           = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& fact = factAt(chain[i]);
        if ((fact.kind != ms::Kind::Farm && fact.kind != ms::Kind::Nm) || fact.mission != current)
        {
            continue;
        }
        if (fact.gate >= 8 && fact.gate <= 10 && (!gateOpen(PChar, fact) || (fact.lackKi != 0 && hasKi(PChar, fact.lackKi))))
        {
            continue;
        }
        for (uint8 slot = 0; slot < fact.nItems; ++slot)
        {
            if (fact.items[slot] != itemId || have >= fact.counts[slot])
            {
                continue;
            }
            const auto gap = static_cast<uint8>(fact.counts[slot] - have);
            if (gap > need)
            {
                need = gap;
            }
        }
    }
    return need;
}

auto shortOf(CCharEntity* PChar, const uint16 itemId) -> bool
{
    return missionNeed(PChar, itemId) > 0;
}

// A real lot, not a pass. hasLottedItem is true for either. PChar null means any member.
auto realLot(const TreasurePoolItem& item, const CCharEntity* PChar) -> bool
{
    for (const auto& lotInfo : item.Lotters)
    {
        if (lotInfo.lot > 0 && lotInfo.member != nullptr && (PChar == nullptr || lotInfo.member->id == PChar->id))
        {
            return true;
        }
    }
    return false;
}

auto selfLotted(CTreasurePool* pool, const CCharEntity* PChar, const uint16 id) -> bool
{
    const auto& items = pool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        if (items[slot].ID == id && realLot(items[slot], PChar))
        {
            return true;
        }
    }
    return false;
}

auto openCopy(CTreasurePool* pool, const uint16 id) -> bool
{
    const auto& items = pool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        if (items[slot].ID == id && !realLot(items[slot], nullptr))
        {
            return true;
        }
    }
    return false;
}

void lotMission(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    auto* pool = PChar->PTreasurePool;
    if (pool == nullptr || PChar->isInEvent() || PChar->isDead())
    {
        return;
    }
    // A real player in the pool is a pass, including an item this bot still needs. passLoot already
    // sent one answer this think. Do not lot a second slot, and do not leave this one unanswered.
    const bool yield = poolPlayer(PChar) != nullptr;
    if (yield && answeredLoot(PChar->id))
    {
        return;
    }
    // Only a slot the player hasn't answered yet is yielded. Once they pass (or it is about to expire),
    // the bot lots what it needs as usual.
    const auto yieldPass = [&](const uint8 slot)
    {
        if (!yield || !lootHeldForPlayer(PChar, slot))
        {
            return false;
        }
        passDrop(bot, packets, PChar, slot);
        return true;
    };
    const bool party = PChar->PParty != nullptr && PChar->PParty->members.size() > 1;
    const auto& items = pool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        const auto id = items[slot].ID;
        if (id == 0 || !missionDrop(id) || pool->hasLottedItem(PChar, slot) || pool->hasPassedItem(PChar, slot))
        {
            continue;
        }
        if (shortOf(PChar, id))
        {
            // One copy is already lotted and not handed out. Another lot can win an exclusive
            // extra that is then lost. Pass the rest when one more copy is the whole shortfall.
            // A fact that still wants more leaves the slot unanswered so it can be lotted after.
            if (selfLotted(pool, PChar, id))
            {
                if (party && missionNeed(PChar, id) <= 1)
                {
                    if (yieldPass(slot))
                    {
                        return;
                    }
                    auto packet = makePacket<GP_CLI_COMMAND_TROPHY_ABSENCE>();
                    packet->as<GP_CLI_COMMAND_TROPHY_ABSENCE>()->TrophyItemIndex = slot;
                    send(bot, packets, *packet);
                    return;
                }
                if (yieldPass(slot))
                {
                    return;
                }
                continue;
            }
            // Two members who each need one should not both spend that lot on the same slot
            // and pass every other copy. Leave a taken slot while another copy is still open.
            // A real player in the pool is not left unanswered: that is the random-award set.
            if (party && realLot(items[slot], nullptr) && openCopy(pool, id))
            {
                if (yieldPass(slot))
                {
                    return;
                }
                continue;
            }
            if (yieldPass(slot))
            {
                return;
            }
            auto* bag = PChar->getStorage(xi::Container::Inventory);
            if (bag == nullptr || bag->GetFreeSlotsCount() == 0)
            {
                continue;
            }
            auto  packet = makePacket<GP_CLI_COMMAND_TROPHY_ENTRY>();
            auto* lot    = packet->as<GP_CLI_COMMAND_TROPHY_ENTRY>();
            lot->TrophyItemIndex   = slot;
            lot->PropertyItemIndex = 0;
            send(bot, packets, *packet);
            return;
        }
        if (yieldPass(slot))
        {
            return;
        }
        if (party)
        {
            auto packet = makePacket<GP_CLI_COMMAND_TROPHY_ABSENCE>();
            packet->as<GP_CLI_COMMAND_TROPHY_ABSENCE>()->TrophyItemIndex = slot;
            send(bot, packets, *packet);
            return;
        }
    }
}

void noteMission(Bot& bot, CCharEntity* PChar)
{
    // A job quest, a subjob quest, or a limit break is not a nation mission. Reading nation 0
    // would log a San d'Oria line and clear the mission fail counter.
    if (!bot.mission || bot.mission->act == MissionAct::Follow || bot.mission->job || bot.mission->subjob || bot.mission->lb || bot.mission->af)
    {
        return;
    }
    if (bot.questAttempt != 0 && bot.questAttemptFact != 0xFFFF)
    {
        const auto* step = nextFact(PChar, bot.questAttemptNation);
        if (step == nullptr || factIndex(step) != bot.questAttemptFact)
        {
            noteQuestGroupEnd(bot, questgroup::GroupEnd::Won, "step moved on");
        }
    }
    auto&      trip = *bot.mission;
    const auto cur  = missionLog(PChar, trip.nation).current;
    if (!trip.seenInit)
    {
        trip.seenCurrent = cur;
        trip.seenInit    = true;
        return;
    }
    if (trip.seenCurrent == cur)
    {
        return;
    }
    const auto prev  = trip.seenCurrent;
    trip.seenCurrent = cur;
    if (prev == ms::kMissionNone && cur != ms::kMissionNone)
    {
        ShowInfoFmt("bots: {} mission accepted {} {}", bot.name, nationWord(trip.nation), cur);
        return;
    }
    if (cur == ms::kMissionNone && prev != ms::kMissionNone && prev < 64 && missionLog(PChar, trip.nation).complete[prev])
    {
        ShowInfoFmt("bots: {} mission complete {} {}", bot.name, nationWord(trip.nation), prev);
        bot.missionFails      = 0;
        bot.missionFailNation = 0xFF;
        bot.missionFailStep   = 0xFF;
        bot.missionFailFact   = 0xFFFF;
        if (prev == 15 && PChar->profile.rank[trip.nation] == 6)
        {
            ShowInfoFmt("bots: {} rank 6", bot.name);
        }
    }
}

// S415 R52 (4, bug fix, no switch): false when nothing was sent. holding() counts a worn item, but a worn item can't be
// traded: the trade used to return silently while talkAt marked the talk acted, and the step ended "event not started"
// (Orcish Axe, Bronze Sword, Parana Shield, Aspir Knife). Now the first worn piece is taken off (0x050, index 0, as a
// client does) and the trade goes on a later tick.
auto sendTrade(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 id, const uint16 targid, const ms::Fact& fact) -> bool
{
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr)
    {
        return false;
    }
    auto  packet = makePacket<GP_CLI_COMMAND_ITEM_TRANSFER>();
    auto* trade  = packet->as<GP_CLI_COMMAND_ITEM_TRANSFER>();
    trade->UniqueNo = id;
    trade->ActIndex = targid;
    for (uint8 i = 0; i < 10; ++i)
    {
        trade->ItemNumTbl[i]           = 0;
        trade->PropertyItemIndexTbl[i] = 0;
    }
    uint8 used[8] = {};
    uint8 count   = 0;
    for (uint8 i = 0; i < fact.nItems && count < 8; ++i)
    {
        // Equipment does not stack, so two Parana Shields are two slots.
        uint32 left     = fact.counts[i];
        int8   wornSlot = -1; // S415 R52c (review 10): this item's worn copy, not an earlier item's
        for (const auto slot : bag->SearchItems(fact.items[i]))
        {
            if (left == 0 || count >= 8)
            {
                break;
            }
            bool repeat = false;
            for (uint8 j = 0; j < count; ++j)
            {
                if (used[j] == slot)
                {
                    repeat = true;
                }
            }
            if (repeat)
            {
                continue;
            }
            const auto* item = bag->GetItem(slot);
            if (item == nullptr || item->getQuantity() == 0 || item->isBusy())
            {
                continue;
            }
            bool worn = false;
            for (uint8 eq = 0; eq < EquipSlotCount; ++eq)
            {
                if (static_cast<const CItem*>(PChar->getEquip(static_cast<SLOTTYPE>(eq))) == item)
                {
                    worn = true;
                    if (wornSlot < 0)
                    {
                        wornSlot = static_cast<int8>(eq);
                    }
                }
            }
            if (worn)
            {
                continue;
            }
            const auto take = std::min<uint32>(left, item->getQuantity());
            used[count]                        = slot;
            trade->ItemNumTbl[count]           = static_cast<uint8>(take);
            trade->PropertyItemIndexTbl[count] = slot;
            left -= take;
            ++count;
        }
        if (left != 0)
        {
            if (wornSlot >= 0)
            {
                auto  off  = makePacket<GP_CLI_COMMAND_EQUIP_SET>();
                auto* gear = off->as<GP_CLI_COMMAND_EQUIP_SET>();
                gear->PropertyItemIndex = 0;
                gear->EquipKind         = static_cast<uint8>(wornSlot);
                gear->Category          = static_cast<uint8>(xi::Container::Inventory);
                send(bot, packets, *off);
                ShowInfoFmt("bots: {} takes off item {} to trade it", bot.name, fact.items[i]);
            }
            return false;
        }
    }
    if (count == 0)
    {
        return false;
    }
    trade->ItemNum = count;
    send(bot, packets, *packet);
    return true;
}

// Arena in the low nibble, menu index in bits 4-8. These mission battlefields are index 0.
// False: nothing was sent. The caller must not mark the trip registered.
auto sendRegister(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint8 area, const uint8 menu) -> bool
{
    const auto* target = PChar->currentEvent != nullptr ? PChar->currentEvent->targetEntity : nullptr;
    auto        at     = target != nullptr ? target->loc.p : PChar->loc.p;
    auto        zone   = PChar->getZone();
    const auto  here   = zone;
    const bool  atOk   = charsPosOk(at);
    const bool  kept   = keepPosition(PChar, at, zone, "battlefield");
    // A repaired spot can be the home point of another zone. That must not go out as this zone's entry.
    if (!atOk || !kept || zone != here)
    {
        return false;
    }
    auto  packet = makePacket<GP_CLI_COMMAND_EVENTENDXZY>();
    auto*       answer = packet->as<GP_CLI_COMMAND_EVENTENDXZY>();
    answer->x          = at.x;
    answer->y          = at.y;
    answer->z          = at.z;
    answer->dir        = static_cast<int8_t>(at.rotation);
    answer->UniqueNo   = target != nullptr ? target->id : PChar->id;
    answer->ActIndex   = target != nullptr ? target->targid : PChar->targid;
    answer->EndPara    = (static_cast<uint32>(menu) << 4) | (area & 0x0F);
    answer->EventNum   = static_cast<uint16_t>(PChar->getZone());
    answer->EventPara  = ms::kEntryEvent;
    answer->Mode       = 1;
    send(bot, packets, *packet);
    return true;
}

// A real player's party is on the battlefield menu, or someone is standing on the door.
auto playerRegistering(CCharEntity* PChar, const position_t& door) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    bool hit = false;
    PChar->loc.zone->ForEachChar([&](CCharEntity* other) {
        if (hit || other == nullptr || other->id == PChar->id || isPoolChar(other->id) || other->isDead())
        {
            return;
        }
        const bool menu = other->isInEvent() && other->currentEvent != nullptr && other->currentEvent->eventId == ms::kEntryEvent;
        if (menu || distance(other->loc.p, door) <= kPlayerGap)
        {
            hit = true;
        }
    });
    return hit;
}

auto otherBotNear(CCharEntity* PChar, const position_t& at) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    // One party talks. The rest keep their place. Off, any other bot still holds the spot, as before.
    if (poolErrandsOn())
    {
        return npcQueuePlace(PChar, at) > 0;
    }
    bool near = false;
    PChar->loc.zone->ForEachChar([&](CCharEntity* other) {
        if (near || other == nullptr || other->id == PChar->id || !isPoolChar(other->id) || other->isDead())
        {
            return;
        }
        if (PChar->PParty != nullptr && other->PParty == PChar->PParty)
        {
            return;
        }
        if (distance(other->loc.p, at) <= kPlayerGap)
        {
            near = true;
        }
    });
    return near;
}

void dropSide(Bot& bot, PacketSystem& packets, const timer::time_point tick)
{
    errand::dropSide(bot, packets, tick, "mission", true);
}

// SUBJOB_LEVEL_FIRST, and only while this bot is alone and under the solo level.
auto subjobLevelsFirst(const CCharEntity* PChar) -> bool
{
    if (!subjobLevelFirstOn() || PChar == nullptr || PChar->PParty != nullptr)
    {
        return false;
    }
    return static_cast<int>(PChar->GetMLevel()) < static_cast<int>(subjobSoloLevel());
}

// CheckMob on a living drop. A down spawn, with SUBJOB_LEVEL_FIRST on, is judged as its max level
// on the same curve. 0: nothing to judge (switch off, or no range was carried).
auto conAtLevel(const uint8 charLevel, const uint8 mobLevel) -> uint8
{
    if (charLevel == 0 || mobLevel == 0)
    {
        return 0;
    }
    const auto exp = charutils::GetBaseExp(charLevel, static_cast<int16>(mobLevel));
    return static_cast<uint8>(preywin::conOfExp(exp));
}

auto subjobDropCon(CCharEntity* PChar, const uint32 mobId, const uint8 maxLevel) -> uint8
{
    if (PChar == nullptr)
    {
        return 0;
    }
    if (mobId != 0)
    {
        auto* mob = dynamic_cast<CBattleEntity*>(zoneutils::GetEntity(mobId, TYPE_MOB));
        if (mob != nullptr && mob->PAI != nullptr && mob->PAI->IsSpawned() && !mob->isDead())
        {
            return static_cast<uint8>(charutils::CheckMob(PChar->GetMLevel(), mob));
        }
    }
    if (!subjobLevelFirstOn())
    {
        return 0;
    }
    return conAtLevel(PChar->GetMLevel(), maxLevel);
}

// The player's own fight, a mob already on them, or someone in their party engaged.
auto subjobPlayerBusy(CCharEntity* who) -> bool
{
    if (who == nullptr)
    {
        return false;
    }
    if (underAttack(who))
    {
        return true;
    }
    if (who->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : who->PParty->members)
    {
        if (member == nullptr || member->PAI == nullptr)
        {
            continue;
        }
        if (member->PAI->IsEngaged() || member->GetBattleTarget() != nullptr)
        {
            return true;
        }
    }
    return false;
}

// One open ask per real player, and one ask per player per 2 hours, from any bot. Main thread only.
struct SubjobHelpSlot
{
    timer::time_point last{};
    timer::time_point openUntil{};
    uint32            openBot{};
};

auto subjobHelpBook() -> std::map<uint32, SubjobHelpSlot>&
{
    static std::map<uint32, SubjobHelpSlot> book;
    return book;
}

constexpr auto kSubjobAskWait = std::chrono::minutes(3);
constexpr auto kSubjobAskCool = std::chrono::hours(2);
constexpr auto kSubjobAskCap  = std::size_t{ 256 };
constexpr auto kSubjobInviteGap = std::chrono::seconds(5);
constexpr uint32 kSubjobInviteKey = 0xE2201u;

// Expired slots go on a write, and again when the book is over the cap. An open ask is kept.
void pruneSubjobAsks(const timer::time_point tick)
{
    auto& book = subjobHelpBook();
    for (auto it = book.begin(); it != book.end();)
    {
        const bool coolOver = it->second.last == timer::time_point{} || tick >= it->second.last + kSubjobAskCool;
        const bool openOver = it->second.openBot == 0 || tick >= it->second.openUntil;
        if (coolOver && openOver)
        {
            it = book.erase(it);
        }
        else
        {
            ++it;
        }
    }
    while (book.size() > kSubjobAskCap)
    {
        auto oldest = book.end();
        for (auto it = book.begin(); it != book.end(); ++it)
        {
            if (it->second.openBot != 0 && tick < it->second.openUntil)
            {
                continue;
            }
            if (oldest == book.end() || it->second.last < oldest->second.last)
            {
                oldest = it;
            }
        }
        if (oldest == book.end())
        {
            break;
        }
        book.erase(oldest);
    }
}

enum class AskTick : uint8
{
    Wait,
    Yielded,
    Farm,
};

auto partyHasId(const CCharEntity* PChar, const uint32 id) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || id == 0)
    {
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member != nullptr && member->id == id)
        {
            return true;
        }
    }
    return false;
}

auto subjobItemLabel(const uint16 item) -> std::string
{
    if (const auto* row = xi::items::lookup(item); row != nullptr)
    {
        return prettyName(row->getName());
    }
    return fmt::format("item {}", item);
}

auto subjobAskLine(const uint32 charId, const uint16 item, const std::string& name) -> std::string
{
    const auto pick = static_cast<int>((charId + item) % 4u);
    if (pick == 1)
    {
        return fmt::format("I need a {} for my subjob quest. Will you help?", name);
    }
    if (pick == 2)
    {
        return fmt::format("Want to party up for a {}?", name);
    }
    if (pick == 3)
    {
        return fmt::format("I'm trying to get a {}. Can you lend a hand?", name);
    }
    return fmt::format("Could you help me get a {}?", name);
}

void closeSubjobAsk(Bot& bot)
{
    if (bot.subjobAskPlayer != 0)
    {
        const auto it = subjobHelpBook().find(bot.subjobAskPlayer);
        if (it != subjobHelpBook().end() && it->second.openBot == bot.charId)
        {
            it->second.openBot = 0;
        }
    }
    bot.subjobAskPlayer  = 0;
    bot.subjobAskName.clear();
    bot.subjobAskHeard.clear();
    bot.subjobAskUntil   = {};
    bot.subjobAskYes     = false;
    bot.subjobAskInvited = false;
    bot.subjobHelpGoneAt = {};
}

void forgetSubjobAsk(Bot& bot)
{
    closeSubjobAsk(bot);
    bot.subjobAskedItem = 0;
    bot.subjobHelp      = false;
}

// The player is gone, said no, or the wait ended. Level first, and do not ask this step again.
void giveUpSubjobAsk(Bot& bot, const uint16 item, const std::string& why)
{
    closeSubjobAsk(bot);
    subhelpClearWindow(bot.charId);
    bot.subjobHelp = false;
    bot.subhelpHand = false;
    if (!why.empty())
    {
        ShowInfoFmt("bots: {} help with item {}: {}", bot.name, item, why);
    }
    yieldSubjob(bot, item, static_cast<int>(subjobSoloLevel()));
}

auto subjobAskable(CCharEntity* who, const timer::time_point tick, const uint32 botId) -> bool
{
    if (who == nullptr || who->inMogHouse() || who->m_isGMHidden || charZoning(who))
    {
        return false;
    }
    if (who->status == xi::Status::Invisible || who->status == xi::Status::Disappear || who->loc.zone == nullptr)
    {
        return false;
    }
    const bool combat  = subjobPlayerBusy(who);
    const bool inEvent = who->isInEvent();
    auto       open    = false;
    auto       cooled  = false;
    const auto it      = subjobHelpBook().find(who->id);
    if (it != subjobHelpBook().end())
    {
        open   = it->second.openBot != 0 && it->second.openUntil > tick && it->second.openBot != botId;
        cooled = it->second.last != timer::time_point{} && tick < it->second.last + kSubjobAskCool;
    }
    return subjob::mayAsk(true, true, true, combat, inEvent, open, cooled, false) == subjob::Ask::Send;
}

// Same zone first, then the same region. One walk of the loaded zones, and only when a tell might go out.
auto subjobAskTarget(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> CCharEntity*
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return nullptr;
    }
    // Empty list: the walk below is the old pick. A listed name is not a candidate.
    const auto& skip     = askSkipChars();
    const bool  skipping = !skip.empty();
    const auto  region     = PChar->loc.zone->GetRegionID();
    const auto  home       = static_cast<uint16>(PChar->getZone());
    CCharEntity* zonePick   = nullptr;
    CCharEntity* regionPick = nullptr;
    zoneutils::ForEachZone([&](CZone* zone)
                           {
                               if (zone == nullptr || zonePick != nullptr)
                               {
                                   return;
                               }
                               const auto zoneId    = static_cast<uint16>(zone->GetID());
                               const bool sameZone  = zoneId == home;
                               const bool sameRegion = zone->GetRegionID() == region;
                               if (!sameZone && !sameRegion)
                               {
                                   return;
                               }
                               for (const auto id : realPlayerIds(static_cast<xi::ZoneId>(zoneId)))
                               {
                                   auto* who = zone->GetCharByID(id);
                                   if (skipping && who != nullptr && askskip::nameListed(skip, who->getName()))
                                   {
                                       continue;
                                   }
                                   if (!subjobAskable(who, tick, bot.charId))
                                   {
                                       continue;
                                   }
                                   if (sameZone)
                                   {
                                       zonePick = who;
                                       return;
                                   }
                                   if (regionPick == nullptr)
                                   {
                                       regionPick = who;
                                   }
                               }
                           });
    if (zonePick != nullptr)
    {
        return zonePick;
    }
    return regionPick;
}

auto subjobHeardFrom(Bot& bot, const std::string& name) -> subjob::HeardReply
{
    auto reply = subjob::HeardReply::Wait;
    const auto take = [&](const std::string& text)
    {
        const auto one = subjob::heardReply(text);
        if (one == subjob::HeardReply::No)
        {
            reply = subjob::HeardReply::No;
        }
        else if (one == subjob::HeardReply::Yes && reply != subjob::HeardReply::No)
        {
            reply = subjob::HeardReply::Yes;
        }
    };
    for (const auto& line : bot.heard)
    {
        if (!isTell(line.kind) || line.from != name)
        {
            continue;
        }
        take(line.text);
        if (reply == subjob::HeardReply::No)
        {
            break;
        }
    }
    // A tell that arrived on a tick think returned before this poll. Chat has already cleared heard.
    if (!bot.subjobAskHeard.empty() && reply != subjob::HeardReply::No)
    {
        take(bot.subjobAskHeard);
    }
    bot.subjobAskHeard.clear();
    return reply;
}

// True when the caller should stop this tick. A tell was sent, a helper window is open, or the bot was sent off to level.
auto holdSubjobAsk(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const uint16 item, const uint16 farmZone) -> bool
{
    if (item == 0 || PChar == nullptr)
    {
        return false;
    }
    if (subhelpTaken(bot.charId))
    {
        return true;
    }
    if (bot.subjobAskPlayer != 0 || subhelpWindowOpen(bot.charId))
    {
        return true;
    }
    const bool askOn  = subjobAskHelpOn();
    const bool helpOn = subjobHelpersOn();
    if ((!askOn && !helpOn) || bot.subjobAskedItem == item)
    {
        yieldSubjob(bot, item, static_cast<int>(subjobSoloLevel()));
        return true;
    }
    const auto zone = farmZone != 0 ? farmZone : static_cast<uint16>(PChar->getZone());
    auto* who = askOn ? subjobAskTarget(bot, PChar, tick) : nullptr;
    if (who == nullptr && !helpOn)
    {
        yieldSubjob(bot, item, static_cast<int>(subjobSoloLevel()));
        return true;
    }
    const auto label = subjobItemLabel(item);
    if (who != nullptr)
    {
        tell(bot, who->getName(), subjobAskLine(bot.charId, item, label));
        ShowInfoFmt("bots: {} asks {} for help with item {}", bot.name, who->getName(), item);
        pruneSubjobAsks(tick);
        auto& slot       = subjobHelpBook()[who->id];
        slot.last        = tick;
        slot.openBot     = bot.charId;
        slot.openUntil   = tick + kSubjobAskWait;
        bot.subjobAskPlayer = who->id;
        bot.subjobAskName   = who->getName();
        bot.subjobAskUntil  = slot.openUntil;
    }
    else
    {
        bot.subjobAskUntil = tick + kSubjobAskWait;
    }
    bot.subjobAskHeard.clear();
    bot.subjobAskedItem  = item;
    bot.subjobAskYes     = false;
    bot.subjobAskInvited = false;
    bot.subjobHelp       = false;
    if (helpOn)
    {
        subhelpOpenWindow(bot.charId, item, zone, static_cast<uint16>(PChar->getZone()), bot.subjobAskUntil);
        subhelpTryShout(bot, PChar, item, label, tick);
    }
    if (bot.mission && bot.mission->subjob)
    {
        dropTrip(bot);
    }
    bot.subjobNext = {};
    releaseSubjobHold(bot);
    return true;
}

// An ask that is already open. Farm once they are in the party. Otherwise wait, or level.
auto pollSubjobAsk(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> AskTick
{
    if (subjob::forgetAsk(subjobAskHelpOn(), bot.subjobAskPlayer != 0) &&
        !subhelp::keepPlayerYes(subjobHelpersOn(), bot.subjobAskYes || subhelpYesId(bot.charId) != 0))
    {
        closeSubjobAsk(bot);
        if (!subjobHelpersOn())
        {
            bot.subjobAskedItem = 0;
            subhelpClearWindow(bot.charId);
            return AskTick::Farm;
        }
    }
    if (PChar == nullptr)
    {
        return AskTick::Farm;
    }
    // A real player's yes, tell or shout, wins over a helper claimed on the earlier pass this tick.
    if (subjobHelpersOn() && !bot.subjobAskYes)
    {
        if (const auto whoId = subhelpYesId(bot.charId); whoId != 0)
        {
            if (auto* who = zoneutils::GetChar(whoId); who != nullptr && !askSkip(who->getName()))
            {
                subhelpDropFromJob(bot.charId);
                if (PChar->PParty != nullptr && !partyHasId(PChar, who->id) && !partyHasRealPlayer(PChar->PParty))
                {
                    leaveParty(bot, packets);
                }
                bot.subjobAskPlayer = who->id;
                bot.subjobAskName   = who->getName();
                bot.subjobAskYes    = true;
                if (bot.subjobAskHeard.empty())
                {
                    bot.subjobAskHeard = "yes";
                }
                if (bot.subjobAskUntil < tick + kSubjobAskWait)
                {
                    bot.subjobAskUntil = tick + kSubjobAskWait;
                }
                subhelpClearYes(bot.charId);
                subhelpClearWindow(bot.charId);
            }
            else if (who != nullptr)
            {
                // Listed. Drop the yes. A window, or a helper who still has the bot, stays.
                // Otherwise clear the leftover hand, and leave a bot-only party.
                subhelpClearYes(bot.charId);
                const bool inParty    = PChar->PParty != nullptr;
                const bool realPlayer = inParty && partyHasRealPlayer(PChar->PParty);
                const auto hand       = askskip::listedYes(subhelpWindowOpen(bot.charId), subhelpTaken(bot.charId), inParty, realPlayer);
                if (hand != askskip::ListedYes::Drop)
                {
                    bot.subhelpHand = false;
                }
                if (hand == askskip::ListedYes::LeaveParty)
                {
                    leaveParty(bot, packets);
                }
            }
            else if (!subhelpWindowOpen(bot.charId) && !subhelpTaken(bot.charId))
            {
                // Logged out, or already off this map, and the window is gone. Do not block the next item.
                subhelpClearYes(bot.charId);
            }
        }
    }
    if (subhelpTaken(bot.charId))
    {
        if (bot.subjobAskPlayer != 0)
        {
            closeSubjobAsk(bot);
        }
        return AskTick::Wait;
    }
    const bool windowDue = subhelpWindowOpen(bot.charId) && bot.subjobAskUntil != timer::time_point{} && tick >= bot.subjobAskUntil;
    if (bot.subjobAskPlayer == 0)
    {
        if (subhelpFailed(bot.charId) || windowDue)
        {
            const auto item = bot.subjobAskedItem;
            subhelpClearWindow(bot.charId);
            giveUpSubjobAsk(bot, item, "no reply");
            return AskTick::Yielded;
        }
        if (subhelpWindowOpen(bot.charId))
        {
            return AskTick::Wait;
        }
        return AskTick::Farm;
    }
    const auto  item = bot.subjobAskedItem;
    const auto& skip = askSkipChars();
    if (!skip.empty() && bot.subjobAskPlayer != 0 && !bot.subjobHelp)
    {
        bool listed = askskip::nameListed(skip, bot.subjobAskName);
        if (!listed)
        {
            if (auto* asked = zoneutils::GetChar(bot.subjobAskPlayer); asked != nullptr)
            {
                listed = askskip::nameListed(skip, asked->getName());
            }
        }
        if (listed)
        {
            const auto* lead = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
            const bool  leads = lead != nullptr && lead->id == bot.subjobAskPlayer;
            const auto  action = askskip::listedOpenAsk(true, false, true, subjobHelpersOn(), subhelpWindowOpen(bot.charId), windowDue, leads);
            if (action == askskip::ListedAsk::WaitOpen)
            {
                // Their id is what still polls the window. Closing it would turn this party into a follow.
                return AskTick::Wait;
            }
            if (action == askskip::ListedAsk::CloseWait)
            {
                // close clears the deadline. The helper window still waits on it.
                const auto until = bot.subjobAskUntil;
                closeSubjobAsk(bot);
                bot.subjobAskUntil = until;
                return AskTick::Wait;
            }
            if (action == askskip::ListedAsk::GiveUp)
            {
                giveUpSubjobAsk(bot, item, "left");
                return AskTick::Yielded;
            }
        }
    }
    if (partyHasId(PChar, bot.subjobAskPlayer))
    {
        bot.subjobHelpGoneAt = {};
        if (!bot.subjobHelp)
        {
            ShowInfoFmt("bots: {} help with item {}: joined", bot.name, item);
            bot.subjobHelp = true;
        }
        const auto it = subjobHelpBook().find(bot.subjobAskPlayer);
        if (it != subjobHelpBook().end() && it->second.openBot == bot.charId)
        {
            it->second.openBot = 0;
        }
        // The player has them. A later zone-in gap must not look like an unanswered shout.
        subhelpClearWindow(bot.charId);
        return AskTick::Farm;
    }
    if (bot.subjobHelp)
    {
        // A zone-in clears PParty for a couple of seconds (partyGapOpen) without a disband.
        // Treating that tick as "left" drops the helper and will not ask again.
        if (charZoning(PChar) || PChar->status == xi::Status::Disappear || partyGapOpen(PChar->id))
        {
            return AskTick::Wait;
        }
        // The helper zoning, or gone from the member list, gets the same grace as a follow.
        // Coming back onto the list resumes the farm. The grace running out is "left".
        if (bot.subjobHelpGoneAt == timer::time_point{})
        {
            bot.subjobHelpGoneAt = tick;
        }
        const bool graceOver = tick - bot.subjobHelpGoneAt >= kPlayerGoneGrace;
        if (subjob::helperGap(false, graceOver) == subjob::HelperGap::Wait)
        {
            return AskTick::Wait;
        }
        giveUpSubjobAsk(bot, item, "left");
        return AskTick::Yielded;
    }
    auto* who = zoneutils::GetChar(bot.subjobAskPlayer);
    const bool zoning = who != nullptr && (who->status == xi::Status::Disappear || charZoning(who));
    const bool missing = who == nullptr || who->loc.zone == nullptr || PChar->loc.zone == nullptr;
    auto       otherRegion = false;
    if (who != nullptr && who->loc.zone != nullptr && PChar->loc.zone != nullptr)
    {
        const bool sameZone   = who->getZone() == PChar->getZone();
        const bool sameRegion = who->loc.zone->GetRegionID() == PChar->loc.zone->GetRegionID();
        otherRegion           = !sameZone && !sameRegion;
    }
    const auto left = subhelp::playerLeft(bot.subjobAskYes, missing, zoning, otherRegion);
    const auto heard   = who != nullptr ? subjobHeardFrom(bot, who->getName()) : subjob::HeardReply::Wait;
    const bool silence = bot.subjobAskUntil != timer::time_point{} && tick >= bot.subjobAskUntil;
    const auto outcome = subjob::askOutcome(heard, silence, left, false);
    if (outcome == subjob::HeardReply::No)
    {
        // The window is still open for someone else, or a helper already took the farm.
        if (subjobHelpersOn() && !bot.subjobAskYes && (subhelpTaken(bot.charId) || (bot.subjobAskUntil != timer::time_point{} && tick < bot.subjobAskUntil)))
        {
            return AskTick::Wait;
        }
        if (subhelpTaken(bot.charId))
        {
            closeSubjobAsk(bot);
            return AskTick::Wait;
        }
        // A window that was already erased is not "still open". Waiting here stalled the turn-in.
        if (subjobHelpersOn() && !bot.subjobAskYes && subhelpWindowOpen(bot.charId) && !windowDue)
        {
            return AskTick::Wait;
        }
        std::string why = "no reply";
        if (left)
        {
            why = "left";
        }
        else if (heard == subjob::HeardReply::No)
        {
            why = "said no";
        }
        giveUpSubjobAsk(bot, item, why);
        return AskTick::Yielded;
    }
    if (outcome == subjob::HeardReply::Yes && who != nullptr && !bot.subjobAskYes)
    {
        ShowInfoFmt("bots: {} help with item {}: {} said yes", bot.name, item, who->getName());
        bot.subjobAskYes = true;
        const auto extra = tick + kSubjobAskWait;
        if (bot.subjobAskUntil < extra)
        {
            bot.subjobAskUntil = extra;
        }
        const auto it = subjobHelpBook().find(who->id);
        if (it != subjobHelpBook().end() && it->second.openUntil < bot.subjobAskUntil)
        {
            it->second.openUntil = bot.subjobAskUntil;
        }
    }
    if (bot.subjobAskYes && !bot.subjobAskInvited && who != nullptr &&
        throttle(bot, kSubjobInviteKey, who->id, kSubjobInviteGap, tick))
    {
        const auto targ = who->getZone() == PChar->getZone() ? who->targid : static_cast<uint16>(0);
        if (inviteChar(bot, packets, who->id, targ))
        {
            bot.subjobAskInvited = true;
        }
    }
    return AskTick::Wait;
}

auto goTo(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const uint16 zoneId, const position_t& pos, const float within) -> Step
{
    auto& trip = *bot.mission;
    // A subjob item walk used to log "(mission)". Nation, job, limit-break and artifact walks stay "mission".
    const char* routeLabel = "mission";
    if (trip.subjob)
    {
        routeLabel = "subjob";
    }
    const auto zone = static_cast<xi::ZoneId>(zoneId);
    if (battlefieldMap(zone) || (pos.x == 0.0f && pos.z == 0.0f))
    {
        stopTrip(bot, tick, "no path");
        return Step::Stopped;
    }
    if (zoning(PChar))
    {
        if (trip.leftAt != timer::time_point{} && tick - trip.leftAt > kEventWait)
        {
            stopTrip(bot, tick, "no path");
            return Step::Stopped;
        }
        return Step::Moving;
    }
    if (PChar->getZone() != zone)
    {
        if (moveMissionsOn())
        {
            // The 30 second wait below is only the zone change. The walk may take the hop cap.
            const auto step = routeToZone(PChar, zone, tick, routeLabel, &bot, &packets, pos);
            if (step == RouteMove::Failed)
            {
                const auto until = routeHopUntil(PChar->id, PChar->getZone(), zone);
                // Stored before the stop, so the short gap does not replace the hop window.
                // Only the clock for this trip. A nation walk must not hold a job or subjob, or the reverse.
                if (until != timer::time_point{} && until > tick)
                {
                    // An artifact hop waits on afNext. missionNext would hold the nation walk for the hop window.
                    auto& slot = trip.af ? bot.afNext : trip.subjob ? bot.subjobNext : (trip.job ? bot.jobNext : bot.missionNext);
                    // JOBQUEST_NOPATH_FIX: the licence walk does not read jobNext. Its window goes on its own hold.
                    if (jobquestNopathFixOn() && trip.job && !trip.lb && !trip.af && !trip.subjob && jobNopathBook().bots[bot.charId].job == 0)
                    {
                        holdLicence(bot.charId, until);
                    }
                    else if (slot < until)
                    {
                        slot = until;
                    }
                }
                // An unfinished farm leg this bot cannot walk drops the errand. A turn-in, or an item
                // already in the bag, keeps the hop window stopTrip is about to store.
                if (trip.subjob && subjobLevelsFirst(PChar))
                {
                    auto item = bot.subjobItem;
                    if (bot.farmItem != 0)
                    {
                        item = bot.farmItem;
                    }
                    const bool holding = item != 0 && inventoryCount(PChar, item) >= 1;
                    if (subjob::farmPathYields(trip.act == MissionAct::Farm, item, holding) && holdSubjobAsk(bot, PChar, tick, item, zoneId))
                    {
                        return Step::Stopped;
                    }
                }
                // JOBQUEST_NOPATH_FIX: the pass, permit or ticket the failed route needed, for stopTrip's park.
                if (jobquestNopathFixOn() && trip.job && !trip.lb && !trip.af && !trip.subjob)
                {
                    jobNopathBook().bots[bot.charId].need = std::string(shipDenied(PChar->getZone(), zone, PChar));
                }
                stopTrip(bot, tick, "no path");
                return Step::Stopped;
            }
            if (step == RouteMove::Zoning)
            {
                if (trip.leftAt == timer::time_point{})
                {
                    trip.leftAt = tick;
                }
            }
            else
            {
                trip.leftAt = {};
            }
            return Step::Moving;
        }
        if (trip.leftAt == timer::time_point{})
        {
            travel(PChar, zone, pos, routeLabel);
            trip.leftAt  = tick;
            trip.actedAt = {};
            return Step::Moving;
        }
        if (tick - trip.leftAt > kEventWait)
        {
            if (trip.hops < 1)
            {
                trip.hops++;
                trip.leftAt = {};
                return Step::Moving;
            }
            stopTrip(bot, tick, "no path");
            return Step::Stopped;
        }
        return Step::Moving;
    }
    trip.leftAt = {};
    trip.hops   = 0;
    // JOBQUEST_NOPATH_FIX: the step's zone is reached, so its no-path ladder starts again at 30 s.
    if (jobquestNopathFixOn() && trip.job && !trip.lb && !trip.af && !trip.subjob)
    {
        jobnopath::succeeded(jobNopathBook(), bot.charId, trip.fact);
    }
    if (distance(PChar->loc.p, pos) > within)
    {
        // routeToZone reports arrival at the zone line. The walk to the NPC then dies on one blocked
        // stand: abandonStuck consumes takeStuck, and guardWalk refuses that same point forever.
        const auto fallback = moveFallbackSeconds();
        if (moveMissionsOn() && fallback > 0)
        {
            const bool newTarget = trip.walkZone != zone || trip.walkAt == timer::time_point{} || std::fabs(trip.walkGoal.x - pos.x) > 1.0f ||
                                   std::fabs(trip.walkGoal.z - pos.z) > 1.0f;
            if (newTarget)
            {
                trip.walkAt    = tick;
                trip.walkCheck = tick;
                trip.walkDist  = distance(PChar->loc.p, pos);
                trip.walkZone  = zone;
                trip.walkGoal  = pos;
                trip.walkHop   = false;
            }
            else if (tick - trip.walkCheck >= std::chrono::seconds(1))
            {
                trip.walkCheck = tick;
                const auto now = distance(PChar->loc.p, pos);
                if (trip.walkDist - now >= 5.0f)
                {
                    trip.walkAt   = tick;
                    trip.walkDist = now;
                }
            }
            const auto stalled = trip.walkAt != timer::time_point{} && tick - trip.walkAt >= std::chrono::seconds(fallback);
            if (!trip.walkHop && (walkBlocked(PChar->id, pos) || stalled))
            {
                if (farProbeOn() || npcReachFixOn())
                {
                    ShowInfoFmt("bots: {} mission walk instant in {}: {} ({:.1f} from the goal)", bot.name, prettyName(PChar->loc.zone->getName()),
                                stalled ? "no gain" : "stuck", distance(PChar->loc.p, pos));
                }
                travel(PChar, zone, pos, routeLabel);
                // A refused travel used to return here, so the bot never walked and the clock never moved.
                trip.walkHop = true;
                if (PChar->requestedZoneChange || PChar->status == xi::Status::Disappear)
                {
                    return Step::Moving;
                }
            }
        }
        walkTo(PChar, pos, within, tick, routeLabel);
        return Step::Moving;
    }
    trip.walkHop  = false;
    trip.walkAt   = {};
    trip.walkZone = {};
    trip.walkGoal = {};
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
    return Step::Arrived;
}

auto resolveNpc(MissionTrip& trip, CCharEntity* PChar, const uint32 npc) -> bool
{
    return errand::resolveNpc(PChar, npc, trip.npcId, trip.targid, trip.at, trip.looked, trip.lookedZone, true);
}

auto chooseGuard(MissionTrip& trip, CCharEntity* PChar, const uint8 nation) -> const ms::Guard*
{
    if (trip.guard != 0xFFFF && trip.guard < std::size(ms::kGuards) && ms::kGuards[trip.guard].nation == nation)
    {
        return &ms::kGuards[trip.guard];
    }
    int best      = -1;
    int bestScore = 0;
    for (std::size_t i = 0; i < std::size(ms::kGuards); ++i)
    {
        const auto& guard = ms::kGuards[i];
        if (guard.nation != nation)
        {
            continue;
        }
        const auto zone = static_cast<xi::ZoneId>(guard.zone);
        int        score = 100000;
        if (PChar->getZone() == zone)
        {
            score = static_cast<int>(distance(PChar->loc.p, spotAt(guard.x, guard.y, guard.z)));
        }
        if (!zoneLocal(zone))
        {
            score += 100000;
        }
        if (guard.home != 0)
        {
            score -= 20000;
        }
        if (best < 0 || score < bestScore)
        {
            best      = static_cast<int>(i);
            bestScore = score;
        }
    }
    if (best < 0)
    {
        return nullptr;
    }
    trip.guard = static_cast<uint16>(best);
    return &ms::kGuards[static_cast<std::size_t>(best)];
}

auto guardCs(const ms::Guard& guard, const ms::Role role) -> uint16
{
    switch (role)
    {
        case ms::Role::First: return guard.firstCs;
        case ms::Role::List: return guard.listCs;
        case ms::Role::Trade11: return guard.trade11;
        case ms::Role::Trade12: return guard.trade12;
        case ms::Role::Finish: return guard.finishCs;
        case ms::Role::Turnin: return guard.turnin;
        default: return 0;
    }
}

void retarget(MissionTrip& trip, const ms::Fact& fact)
{
    const auto index = factIndex(&fact);
    if (trip.fact == index)
    {
        return;
    }
    trip.fact       = index;
    trip.acted      = false;
    trip.looked     = false;
    trip.registered = false;
    trip.leftAt     = {};
    trip.actedAt    = {};
    trip.playerAt   = {};
    trip.expectCsid = fact.csid;
    trip.option     = fact.option;
    trip.hops           = 0;
    trip.talkTries      = 0;
    trip.defaultRetalks = 0;
    trip.talkWaitLogged = false;
    trip.farmNoted      = false;
    trip.bcnmLogged = false;
    trip.npcId      = 0;
    trip.mobId      = 0;
    trip.farmItem   = 0;
    trip.jobUpdated = false;
    trip.queueLogged = false;
    trip.queueAt     = 0;
    trip.queueSince  = {};
}

void armCircleDoor(Bot& bot, CCharEntity* PChar);

void armDoor(Bot& bot, CCharEntity* PChar)
{
    armCircleDoor(bot, PChar);
}

struct Peer
{
    Bot*             bot{};
    CCharEntity*     ch{};
    const ms::Fact*  fact{};
    bool             alive{};
};

auto sameCohort(const Bot& a, const Bot& b) -> bool
{
    const auto side = botCohort(a);
    return side != 0 && side == botCohort(b);
}

// Cohort bots only walk with their own cohort. Pool bots only walk with other pool bots.
auto errandMate(const Bot& a, const Bot& b) -> bool
{
    if (a.citizen || b.citizen)
    {
        return false;
    }
    if (endgameBot(a) || endgameBot(b))
    {
        return endgameBot(a) && endgameBot(b) && sameCohort(a, b);
    }
    return poolErrandBot(a) && poolErrandBot(b);
}

auto collectPeers(Bot& bot, CCharEntity* PChar) -> std::vector<Peer>
{
    std::vector<Peer> peers;
    const auto        nation = nationId(PChar);
    auto              add    = [&](Bot& who, CCharEntity* ch) {
        if (ch == nullptr || nationId(ch) != nation || !errandMate(bot, who))
        {
            return;
        }
        Peer peer;
        peer.bot   = &who;
        peer.ch    = ch;
        peer.fact  = nextFact(ch, nation);
        peer.alive = usable(ch);
        peers.push_back(peer);
    };
    add(bot, PChar);
    if (PChar->PParty == nullptr)
    {
        return peers;
    }
    for (auto* member : PChar->PParty->members)
    {
        auto* ch = dynamic_cast<CCharEntity*>(member);
        if (ch == nullptr || ch == PChar)
        {
            continue;
        }
        auto* who = missionBot(ch->id);
        if (who == nullptr)
        {
            continue;
        }
        add(*who, ch);
    }
    return peers;
}

// True when this character may be the one who sends 0x05C. A farm or NM has no entrance rule.
auto registrantFor(CCharEntity* PChar, const ms::Fact* fact) -> bool;

// The leader walks a fight when they themselves can register. A talk is one bot at a time:
// the leader if they are still on that step, otherwise the lowest id member who is.
auto pickActor(const std::vector<Peer>& peers, CCharEntity* leader, const Peer*& stepPeer) -> const Peer*
{
    stepPeer          = nullptr;
    uint16    earliest = 0xFFFF;
    const Peer* lead   = nullptr;
    for (const auto& peer : peers)
    {
        if (peer.ch == leader)
        {
            lead = &peer;
        }
        if (peer.fact != nullptr && factIndex(peer.fact) < earliest)
        {
            earliest = factIndex(peer.fact);
            stepPeer = &peer;
        }
    }
    if (stepPeer == nullptr)
    {
        return nullptr;
    }
    const bool fight = fightStep(stepPeer->fact->kind);
    if (fight)
    {
        if (lead != nullptr && lead->alive && registrantFor(lead->ch, stepPeer->fact))
        {
            return lead;
        }
    }
    else if (lead != nullptr && lead->alive && lead->fact != nullptr && factIndex(lead->fact) == earliest)
    {
        return lead;
    }
    const Peer* actor = nullptr;
    for (const auto& peer : peers)
    {
        if (!peer.alive || peer.fact == nullptr || factIndex(peer.fact) != earliest)
        {
            continue;
        }
        if (actor == nullptr || peer.ch->id < actor->ch->id)
        {
            actor = &peer;
        }
    }
    return actor;
}

auto finishKnown(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 option) -> bool
{
    endCutscene(bot, packets, PChar, option);
    if (bot.mission)
    {
        bot.mission->acted      = false;
        bot.mission->actedAt    = {};
        bot.mission->looked     = false;
        bot.mission->expectCsid = 0;
        noteMission(bot, PChar);
    }
    return true;
}

auto livingMob(CCharEntity* PChar, const uint32 id) -> CBattleEntity*
{
    auto* mob = dynamic_cast<CBattleEntity*>(zoneutils::GetEntity(id, TYPE_MOB));
    if (mob == nullptr || mob->isDead() || mob->PAI == nullptr || !mob->PAI->IsSpawned() || mob->getZone() != PChar->getZone())
    {
        return nullptr;
    }
    return mob;
}

// A battlefield the runner knows how to enter. Qu'Bia and the Shadow Lord are the rank-6 rows.
// parent 0 is a normal zone: travel() to the entrance. Otherwise travel() stops in the parent
// and 0x05E takes the zoneline. travel() is never aimed at the battlefield map.
constexpr uint8 kGateEq   = 1;
constexpr uint8 kGateGe   = 2;
constexpr uint8 kGateKey  = 3;
constexpr uint8 kGateDone = 4;
constexpr uint8 kOwn      = 255;

struct Rule
{
    uint8  nation;
    uint8  mission;
    uint8  status;
    uint16 ki;
    uint8  gate;
};

struct ExitNpc
{
    uint32 npc;
    float  x;
    float  y;
    float  z;
};

struct Circle
{
    const char* name;
    uint16      bcnmId;
    uint16      zone;
    uint32      entry;
    float       ex;
    float       ey;
    float       ez;
    uint16      parent;
    uint32      line;
    float       lx;
    float       ly;
    float       lz;
    uint8       menu;
    uint8       fixedArea;
    uint8       minPlayers;
    uint8       levelCap; // 0: main.MAX_LEVEL
    uint8       nFacts;
    ms::FactId  facts[3];
    Rule        registrant[2];
    Rule        helper[2];
    ExitNpc     exits[3];
};

constexpr auto packLine(const char a, const char b, const char c, const char d) -> uint32
{
    return static_cast<uint32>(static_cast<uint8>(a)) | (static_cast<uint32>(static_cast<uint8>(b)) << 8) |
           (static_cast<uint32>(static_cast<uint8>(c)) << 16) | (static_cast<uint32>(static_cast<uint8>(d)) << 24);
}

constexpr Circle kCircles[] = {
    { "save the children", 32, 140, 17350951u, -165.357f, -11.672f, 77.771f, 0, 0, 0.0f, 0.0f, 0.0f, 0, 1, 1, 0, 1,
      { ms::FactId::SandyBcnm13, ms::FactId::SandyBcnm13 },
      { { 0, 2, 2, 0, kGateEq }, {} },
      { { 0, 2, 2, 0, kGateGe }, { 0, 2, 0, 0, kGateDone } },
      {} },
    { "rank 2 horlais", 0, 139, 17347120u, -502.952f, 158.290f, -212.555f, 142, packLine('z', '3', 'y', '8'), 443.240f, -43.033f, 169.684f, 0, 0, 1, 0, 2,
      { ms::FactId::BastokWaitHorlais, ms::FactId::WindyWaitHorlais },
      { { 1, 8, 9, 0, kGateGe }, { 2, 8, 9, 0, kGateGe } },
      { { kOwn, 5, 0, 0, kGateDone }, {} },
      { { 17347121u, -416.581f, 118.290f, -27.347f }, { 17347122u, -176.798f, -1.709f, 152.569f }, { 17347123u, 63.131f, -121.709f, 332.551f } } },
    { "rank 2 waughroon", 64, 144, 17367784u, -339.601f, 104.304f, -260.341f, 143, packLine('z', '3', 'z', '2'), 117.365f, -43.612f, -140.074f, 0, 0, 1, 0, 2,
      { ms::FactId::SandyWaitWaugh, ms::FactId::WindyWaitWaugh },
      { { 0, 8, 10, 0, kGateGe }, { 2, 9, 10, 0, kGateGe } },
      { { kOwn, 5, 0, 0, kGateDone }, {} },
      { { 17367785u, -260.800f, 60.304f, -139.564f }, { 17367786u, -60.971f, 0.304f, 20.262f }, { 17367787u, 139.246f, -59.695f, 140.031f } } },
    { "rank 2 balgas", 96, 146, 17375822u, 298.946f, -124.124f, 341.304f, 145, packLine('z', '4', '1', '2'), -139.999f, -7.532f, -300.329f, 0, 0, 1, 0, 2,
      { ms::FactId::SandyWaitBalgas, ms::FactId::BastokWaitBalgas },
      { { 0, 9, 0, ms::kKiDark, kGateKey }, { 1, 9, 0, ms::kKiDark, kGateKey } },
      { { kOwn, 5, 0, 0, kGateDone }, {} },
      { { 17375823u, -139.043f, 55.885f, -140.739f }, { 17375824u, 21.007f, -4.114f, 59.248f }, { 17375825u, 180.940f, -64.114f, 259.256f } } },
    { "rank 5 qubia", 512, 206, 17621587u, -213.708f, -24.624f, 20.092f, 204, packLine('z', '5', 'o', '2'), 244.965f, -26.953f, 59.998f, 0, 0, 1, 0, 3,
      { ms::FactId::SandyWaitQubia, ms::FactId::BastokWaitQubia, ms::FactId::WindyWaitQubia },
      { { kOwn, 14, 11, 0, kGateEq }, {} },
      { { kOwn, 14, 0, 0, kGateDone }, {} },
      { { 17621588u, -399.882f, -199.500f, 496.178f }, { 17621589u, 0.015f, 0.499f, 96.205f }, { 17621590u, 399.915f, 200.499f, -303.828f } } },
    { "shadow lord", 160, 165, 17453301u, -115.849f, -8.657f, 0.000f, 162, packLine('z', '4', 'i', '2'), -559.607f, -72.731f, 59.959f, 0, 0, 1, 0, 3,
      { ms::FactId::SandyWaitLord, ms::FactId::BastokWaitLord, ms::FactId::WindyWaitLord },
      { { kOwn, 15, 3, 0, kGateEq }, {} },
      { { kOwn, 15, 0, 0, kGateDone }, { kOwn, 15, 3, 0, kGateGe } },
      { { 17453302u, -435.850f, -169.650f, -240.000f }, { 17453303u, -755.849f, -409.650f, -480.000f }, { 17453304u, -1075.849f, -649.650f, -720.000f } } },
};

// The Holy Crest. Menu index 1, arena 1. minPlayers 0: the mission registrant rules do not apply.
constexpr Circle kHolyCrest = {
    "holy crest", 33, 140, 17350951u, -165.357f, -11.672f, 77.771f, 0, 0, 0.0f, 0.0f, 0.0f, 1, 1, 0, 0, 0, {}, {}, {}, {},
};

// Parent zonelines for the two battlefield maps. travel() is never aimed at either zone.
struct MapDoor
{
    uint16 zone;
    uint16 parent;
    uint32 line;
    float  lx;
    float  ly;
    float  lz;
};

// Qu'Bia and the Throne Room. The parent line is the one already stored on that circle.
auto mapFor(const uint16 zone) -> const MapDoor*
{
    if (zone != 206 && zone != 165)
    {
        return nullptr;
    }
    static MapDoor doors[2]{};
    static bool    ready = false;
    if (!ready)
    {
        ready        = true;
        uint8 filled = 0;
        for (const auto& row : kCircles)
        {
            if (filled >= 2 || (row.zone != 206 && row.zone != 165))
            {
                continue;
            }
            doors[filled].zone   = row.zone;
            doors[filled].parent = row.parent;
            doors[filled].line   = row.line;
            doors[filled].lx     = row.lx;
            doors[filled].ly     = row.ly;
            doors[filled].lz     = row.lz;
            ++filled;
        }
    }
    for (const auto& door : doors)
    {
        if (door.zone == zone)
        {
            return &door;
        }
    }
    return nullptr;
}

auto leaderChar(CCharEntity* PChar) -> CCharEntity*;

auto circleInZone(const uint16 zone) -> const Circle*;

// Entrance, parent line, and exits. The caller's bcnm, menu, and player rules stay as they were.
void copyCirclePlace(Circle& row, const Circle& src)
{
    row.entry    = src.entry;
    row.ex       = src.ex;
    row.ey       = src.ey;
    row.ez       = src.ez;
    row.parent   = src.parent;
    row.line     = src.line;
    row.lx       = src.lx;
    row.ly       = src.ly;
    row.lz       = src.lz;
    row.exits[0] = src.exits[0];
    row.exits[1] = src.exits[1];
    row.exits[2] = src.exits[2];
}

// Shattering Stars. One circle per old job. maxPlayers on the server is 1, so minPlayers stays 0.
// The entrance, parent line, and exits are the same burning circles the rank battles use.
auto maatCircle(const uint8 job) -> const Circle*
{
    struct JobRow
    {
        uint16 zone;
        uint16 bcnm;
        uint8  menu;
    };
    // WAR MNK WHM BLM RDM THF PLD DRK BST BRD RNG SAM NIN DRG SMN
    static constexpr JobRow kJob[15] = {
        { 139, 5, 5 },   { 146, 101, 5 }, { 146, 102, 6 }, { 139, 6, 6 },  { 144, 70, 6 },
        { 144, 71, 7 },  { 206, 517, 5 }, { 206, 518, 6 }, { 144, 72, 8 },  { 206, 519, 7 },
        { 139, 7, 7 },   { 168, 194, 2 }, { 168, 195, 3 }, { 168, 196, 4 }, { 146, 103, 7 },
    };
    static Circle rows[15]{};
    static bool   init = false;
    if (!init)
    {
        init = true;
        for (uint8 i = 0; i < 15; ++i)
        {
            auto& row = rows[i];
            row.name       = "maat";
            row.bcnmId     = kJob[i].bcnm;
            row.zone       = kJob[i].zone;
            row.menu       = kJob[i].menu;
            row.minPlayers = 0;
            row.fixedArea  = 0;
            row.levelCap   = 0;
            row.nFacts     = 0;
            if (const auto* src = circleInZone(kJob[i].zone))
            {
                copyCirclePlace(row, *src);
            }
            else
            {
                // Chamber of Oracles. The quest teleport lands on this entrance. There is no parent line here.
                row.entry    = 17465524u;
                row.ex       = -220.147f;
                row.ey       = -1.882f;
                row.ez       = 22.995f;
                row.parent   = 0;
                row.exits[0] = { 17465525u, -0.039f, 97.124f, -306.483f };
                row.exits[1] = { 17465526u, -0.014f, -2.874f, -66.402f };
                row.exits[2] = { 17465527u, 0.016f, -102.874f, 173.852f };
            }
        }
    }
    if (job < 1 || job > 15)
    {
        return nullptr;
    }
    return &rows[job - 1];
}

// Beyond Infinity. Horlais Peak, the same burning circle as Maat's WAR fight. Menu index 20
// is the battlefield's own index. minPlayers stays 0: the break waits for a party itself.
auto beyondCircle() -> const Circle*
{
    static Circle row{};
    static bool   init = false;
    if (!init)
    {
        init           = true;
        row.name       = "beyond infinity";
        row.bcnmId     = 20;
        row.zone       = 139;
        row.menu       = 20;
        row.minPlayers = 0;
        row.fixedArea  = 0;
        row.levelCap   = 0;
        row.nFacts     = 0;
        if (const auto* src = circleInZone(139))
        {
            copyCirclePlace(row, *src);
        }
    }
    return &row;
}

auto circleFor(const ms::Fact* fact) -> const Circle*
{
    if (fact == nullptr)
    {
        return nullptr;
    }
    // Beyond Infinity. Nation 255, Horlais, and mission 0 so it is not a Maat job row.
    if (fact->kind == ms::Kind::Bcnm && fact->nation == 255 && fact->zone == 139 && fact->mission == 0)
    {
        return beyondCircle();
    }
    // Shattering Stars. Nation 255 and a job in mission, and not Ghelsba, where Holy Crest lives.
    if (fact->kind == ms::Kind::Bcnm && fact->nation == 255 && fact->zone != 140 && fact->mission >= 1 && fact->mission <= 15)
    {
        return maatCircle(static_cast<uint8>(fact->mission));
    }
    // Holy Crest is a job-quest battlefield. Its fact is not in the mission table. Nation 255 marks those rows.
    if (fact->kind == ms::Kind::Bcnm && fact->zone == 140 && fact->nation == 255)
    {
        return &kHolyCrest;
    }
    bool inTable = false;
    for (std::size_t i = 0; i < std::size(ms::kFacts); ++i)
    {
        if (fact == &ms::kFacts[i])
        {
            inTable = true;
            break;
        }
    }
    if (!inTable)
    {
        return nullptr;
    }
    const auto id = static_cast<ms::FactId>(fact - ms::kFacts);
    for (const auto& row : kCircles)
    {
        for (uint8 i = 0; i < row.nFacts; ++i)
        {
            if (row.facts[i] == id)
            {
                return &row;
            }
        }
    }
    return nullptr;
}

auto circleOfTrip(const MissionTrip& trip) -> const Circle*
{
    if (trip.fact == 900)
    {
        return circleFor(jobRainbow());
    }
    // Subjob rows are 3000 and up and have no circle. Only a limit-break trip reads the 2000 table.
    // Expansion doors are 4000 and expansion quests are 5000. Neither has a circle.
    if (trip.subjob || trip.fact >= kDoorFactBase)
    {
        return nullptr;
    }
    if (trip.lb && trip.fact >= 2000 && trip.fact < 2000 + kLbFactCount)
    {
        return circleFor(lbFactAt(static_cast<std::size_t>(trip.fact - 2000)));
    }
    if (!trip.lb && trip.fact >= 1000)
    {
        const auto& rows = jobFactRows();
        const auto  at   = static_cast<std::size_t>(trip.fact - 1000);
        if (at >= rows.size())
        {
            return nullptr;
        }
        return circleFor(&rows[at]);
    }
    if (trip.fact >= static_cast<uint16>(ms::FactId::Count))
    {
        return nullptr;
    }
    return circleFor(&ms::kFacts[trip.fact]);
}

auto circleInZone(const uint16 zone) -> const Circle*
{
    for (const auto& row : kCircles)
    {
        if (row.zone == zone)
        {
            return &row;
        }
    }
    return nullptr;
}

auto ruleMatch(CCharEntity* PChar, const Rule& rule) -> bool
{
    if (rule.gate == 0 || PChar == nullptr)
    {
        return false;
    }
    const auto nation = rule.nation == kOwn ? nationId(PChar) : rule.nation;
    if (nation > 2 || rule.mission >= 64)
    {
        return false;
    }
    const auto& log = missionLog(PChar, nation);
    switch (rule.gate)
    {
        case kGateDone:
            return log.complete[rule.mission];
        case kGateEq:
            return log.current == rule.mission && missionStatus(PChar, nation) == rule.status;
        case kGateGe:
            return log.current == rule.mission && missionStatus(PChar, nation) >= rule.status;
        case kGateKey:
            return log.current == rule.mission && hasKi(PChar, rule.ki);
        default:
            return false;
    }
}

auto mayRegister(CCharEntity* PChar, const Circle& circle) -> bool
{
    for (const auto& rule : circle.registrant)
    {
        if (ruleMatch(PChar, rule))
        {
            return true;
        }
    }
    return false;
}

auto mayEnter(CCharEntity* PChar, const Circle& circle) -> bool
{
    // Beyond Infinity. BattlefieldQuest lets a member in when the quest is accepted or already
    // completed. The Soul Gem Clasp is only required from the registrant.
    if (circle.bcnmId == 20 && circle.zone == 139)
    {
        return PChar != nullptr && charutils::getQuestStatus(PChar, 3, 137) >= 1;
    }
    if (mayRegister(PChar, circle))
    {
        return true;
    }
    for (const auto& rule : circle.helper)
    {
        if (ruleMatch(PChar, rule))
        {
            return true;
        }
    }
    return false;
}

auto registrantFor(CCharEntity* PChar, const ms::Fact* fact) -> bool
{
    const auto* circle = circleFor(fact);
    if (circle == nullptr)
    {
        return true;
    }
    return mayRegister(PChar, *circle);
}

auto levelBlocked(CCharEntity* PChar, const Circle& circle) -> bool
{
    if (PChar == nullptr)
    {
        return true;
    }
    if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelSync))
    {
        return true;
    }
    const auto cap = circle.levelCap != 0 ? circle.levelCap : settings::get<uint8>("main.MAX_LEVEL");
    return cap != 0 && PChar->GetMLevel() > cap;
}

auto partySynced(CCharEntity* PChar) -> bool
{
    auto synced = [](const CCharEntity* who) -> bool {
        return who != nullptr && who->StatusEffectContainer != nullptr && who->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelSync);
    };
    if (synced(PChar))
    {
        return true;
    }
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (synced(dynamic_cast<const CCharEntity*>(member)))
        {
            return true;
        }
    }
    return false;
}

auto lossesFull(const Bot& bot, const uint16 id, const timer::time_point tick) -> bool
{
    return bot.bcnmLossId == id && bot.bcnmLosses >= kLossCap && bot.bcnmLossAt != timer::time_point{} && tick - bot.bcnmLossAt < kLossWindow;
}

void stampParty(CCharEntity* PChar, const uint16 id, const timer::time_point tick, const bool won)
{
    auto one = [&](Bot* who) {
        if (who == nullptr)
        {
            return;
        }
        if (won)
        {
            if (who->bcnmLossId == id)
            {
                who->bcnmLosses = 0;
                who->bcnmLossAt = {};
            }
            who->bcnmRestUntil = {};
            return;
        }
        if (who->bcnmLossId != id || who->bcnmLossAt == timer::time_point{} || tick - who->bcnmLossAt >= kLossWindow)
        {
            who->bcnmLossId   = id;
            who->bcnmLosses   = 1;
            who->bcnmLossAt   = tick;
        }
        else if (who->bcnmLosses < 250)
        {
            who->bcnmLosses++;
        }
        who->bcnmRestUntil = tick + kLossRest;
    };
    if (auto* self = missionBot(PChar->id); self != nullptr)
    {
        one(self);
    }
    if (PChar->PParty == nullptr)
    {
        return;
    }
    for (auto* member : PChar->PParty->members)
    {
        auto* ch = dynamic_cast<CCharEntity*>(member);
        if (ch == nullptr || ch == PChar)
        {
            continue;
        }
        one(missionBot(ch->id));
    }
}

auto realWithin(CCharEntity* PChar, const position_t& at, const float gap) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    bool near = false;
    PChar->loc.zone->ForEachChar([&](CCharEntity* other) {
        if (near || other == nullptr || other->id == PChar->id || isPoolChar(other->id) || other->isDead() || other->status != xi::Status::Normal)
        {
            return;
        }
        if (distance(other->loc.p, at) <= gap)
        {
            near = true;
        }
    });
    return near;
}

// A real player is on this zone's entry menu, or already inside one of its battlefields.
auto realInside(CCharEntity* PChar) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    bool hit = false;
    PChar->loc.zone->ForEachChar([&](CCharEntity* other) {
        if (hit || other == nullptr || other->id == PChar->id || isPoolChar(other->id))
        {
            return;
        }
        if (other->PBattlefield != nullptr)
        {
            hit = true;
            return;
        }
        if (other->isInEvent() && other->currentEvent != nullptr && other->currentEvent->eventId == ms::kEntryEvent)
        {
            hit = true;
        }
    });
    return hit;
}

auto areaFree(CBattlefieldHandler* handler, const uint8 area) -> bool
{
    if (handler == nullptr || area == 0)
    {
        return false;
    }
    auto* row = handler->GetBattlefieldByArea(area);
    return row == nullptr || !row->IsOccupied();
}

// 0: no arena we are willing to take. The last free arena is left when a real player is within 20 yalms.
auto chooseArea(CCharEntity* PChar, const Circle& circle) -> uint8
{
    auto* handler = PChar->loc.zone != nullptr ? PChar->loc.zone->battlefieldHandler() : nullptr;
    if (handler == nullptr)
    {
        return 0;
    }
    const auto door = spotAt(circle.ex, circle.ey, circle.ez);
    if (circle.fixedArea != 0)
    {
        if (!areaFree(handler, circle.fixedArea) || realWithin(PChar, door, kLastSlot))
        {
            return 0;
        }
        return circle.fixedArea;
    }
    const auto max = handler->MaxBattlefieldAreas();
    uint8      free  = 0;
    uint8      first = 0;
    for (uint8 area = 1; area <= max && area < 16; ++area)
    {
        if (!areaFree(handler, area))
        {
            continue;
        }
        ++free;
        if (first == 0)
        {
            first = area;
        }
    }
    if (first == 0 || (free == 1 && realWithin(PChar, door, kLastSlot)))
    {
        return 0;
    }
    return first;
}

void sendZoneLine(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 id)
{
    auto  packet = makePacket<GP_CLI_COMMAND_MAPRECT>();
    auto* line   = packet->as<GP_CLI_COMMAND_MAPRECT>();
    line->RectID         = id;
    line->x              = PChar->loc.p.x;
    line->y              = PChar->loc.p.y;
    line->z              = PChar->loc.p.z;
    line->ActIndex       = PChar->targid;
    line->MyRoomExitBit  = static_cast<uint8_t>(GP_CLI_COMMAND_MAPRECT_MYROOMEXITBIT::Default);
    line->MyRoomExitMode = static_cast<uint8_t>(GP_CLI_COMMAND_MAPRECT_MYROOMEXITMODE::AreaEnteredFrom);
    send(bot, packets, *packet);
}

auto approachMap(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const MapDoor& map, const position_t& at) -> Step;

// Walk to the entrance. A battlefield map is reached by the parent zoneline, never by travel().
// A parent of 0 travels to the entrance. Every other circle is the same walk as approachMap.
auto approachCircle(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const Circle& circle) -> Step
{
    const auto door = spotAt(circle.ex, circle.ey, circle.ez);
    if (circle.parent == 0 && PChar->getZone() != static_cast<xi::ZoneId>(circle.zone))
    {
        return goTo(bot, packets, PChar, tick, circle.zone, door, kStand);
    }
    const MapDoor map{ circle.zone, circle.parent, circle.line, circle.lx, circle.ly, circle.lz };
    return approachMap(bot, packets, PChar, tick, map, door);
}

// Same parent-line entry as a circle, then walk to the NPC. Used for the throne-room door and a
// zone-in that must not travel() onto the map.
auto approachMap(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const MapDoor& map, const position_t& at) -> Step
{
    auto&      trip = *bot.mission;
    const auto zone = static_cast<xi::ZoneId>(map.zone);
    if (PChar->getZone() == zone)
    {
        trip.leftAt = {};
        if (distance(PChar->loc.p, at) > kStand)
        {
            walkTo(PChar, at, kStand, tick, "mission");
            return Step::Moving;
        }
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return Step::Arrived;
    }
    const auto parent = static_cast<xi::ZoneId>(map.parent);
    const auto line   = spotAt(map.lx, map.ly, map.lz);
    if (PChar->getZone() != parent)
    {
        return goTo(bot, packets, PChar, tick, map.parent, line, 4.0f);
    }
    if (zoning(PChar))
    {
        return Step::Moving;
    }
    if (distance(PChar->loc.p, line) > 4.0f)
    {
        walkTo(PChar, line, 4.0f, tick, "mission");
        return Step::Moving;
    }
    if (trip.leftAt != timer::time_point{})
    {
        if (tick - trip.leftAt < kEventWait)
        {
            return Step::Moving;
        }
        trip.leftAt = {};
        if (trip.hops >= 1)
        {
            stopTrip(bot, tick, "no path");
            return Step::Stopped;
        }
        trip.hops++;
    }
    sendZoneLine(bot, packets, PChar, map.line);
    trip.leftAt = tick;
    return Step::Moving;
}

auto leaderOnCircle(CCharEntity* PChar) -> const Circle*
{
    auto* lead = leaderChar(PChar);
    if (lead == nullptr)
    {
        return nullptr;
    }
    return circleFor(nextFact(lead, nationId(lead)));
}

// S415 R25: the leader is at its next mission's circle (a battlefield it is actually at, not one its next step only
// names). S415 R26: standing in the circle's zone is not enough (a party camped in that zone released its members'
// trips): the leader is inside a battlefield, or within kAtCircleRange of the circle's door. A bot leader on a mission
// trip of its own is the caller's other test (memberTripHeld's leaderTrip). bot_party_ready.h atCircle.
auto leaderAtCircle(CCharEntity* PChar) -> bool
{
    const auto* lead = leaderChar(PChar);
    if (lead == nullptr || lead->loc.zone == nullptr)
    {
        return false;
    }
    const auto* circle = leaderOnCircle(PChar);
    if (circle == nullptr)
    {
        return false;
    }
    const bool zone = static_cast<uint16>(lead->getZone()) == circle->zone;
    return partyready::atCircle(zone, lead->PBattlefield != nullptr, zone ? distance(lead->loc.p, spotAt(circle->ex, circle->ey, circle->ez)) : 0.0f);
}

auto partyOnCircle(CCharEntity* PChar, const Circle& circle) -> bool
{
    auto on = [&](CCharEntity* who) -> bool {
        return who != nullptr && circleFor(nextFact(who, nationId(who))) == &circle;
    };
    if (on(PChar))
    {
        return true;
    }
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    for (auto* member : PChar->PParty->members)
    {
        if (on(dynamic_cast<CCharEntity*>(member)))
        {
            return true;
        }
    }
    return false;
}

// followIn must not talk an unqualified member in. The server copies the battlefield
// effect onto everyone in the zone, including someone the entry rule rejects.
auto holdsEntry(CCharEntity* PChar) -> bool
{
    if (!missionBcnmOn() || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    const auto* here = circleInZone(static_cast<uint16>(PChar->getZone()));
    if (here == nullptr || !partyOnCircle(PChar, *here))
    {
        return false;
    }
    return !mayEnter(PChar, *here) || levelBlocked(PChar, *here);
}

} // namespace

// Drop only a subjob trip. The hourly wait, a nation-walk pause, and a rescue shard on this
// errand must not keep the bot. Logged once per item.
void yieldSubjob(Bot& bot, const uint16 item, const int soloLevel)
{
    if (bot.mission && bot.mission->subjob)
    {
        dropTrip(bot);
    }
    bot.subjobNext = {};
    releaseSubjobHold(bot);
    if (item == 0)
    {
        return;
    }
    if (bot.subjobYieldItem != item)
    {
        ShowInfoFmt("bots: {} levels first: item {} needs lv {}", bot.name, item, soloLevel);
    }
    bot.subjobYieldItem = item;
}

// A shout "yes" in the shout zone. The 2 hour book is the same one a tell ask stamps.
// Another bot's open ask keeps the player: no second invite, and that wait is not restarted.
auto noteSubjobShoutYes(const uint32 playerId, const uint32 botId, const timer::time_point tick) -> bool
{
    if (playerId == 0 || botId == 0)
    {
        return false;
    }
    pruneSubjobAsks(tick);
    auto&      book = subjobHelpBook();
    const auto it   = book.find(playerId);
    if (it != book.end() && it->second.openBot != 0 && it->second.openBot != botId && tick < it->second.openUntil)
    {
        return false;
    }
    auto& slot = book[playerId];
    slot.last  = tick;
    slot.openBot = botId;
    if (slot.openUntil < tick + kSubjobAskWait)
    {
        slot.openUntil = tick + kSubjobAskWait;
    }
    return true;
}

// Defined with the licence walker. A wounds step is Chocobo's Wounds, not every job trip.
auto woundsTrip(const Bot& bot) -> bool;

// The quest bit was restored and came clear again. Leave the licence trip down for one hop window.
void holdWoundsTrip(Bot& bot, CCharEntity* PChar, timer::time_point tick, bool licenceOnly);
void noteGrassHour(Bot& bot, const timer::time_point tick);

auto missionFinish(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || PChar->currentEvent == nullptr)
    {
        return false;
    }
    // Chocobo's Wounds finishes its own cutscene. It runs from MOVE_SERVICES while MISSIONS is off.
    // Cancelling that scene sends an option other than 1, and the script records a decline.
    // Any other job trip still cancels while MISSIONS is off, before a battlefield entry can register.
    if (!missionsOn() && !woundsTrip(bot) && !(bot.mission && (bot.mission->subjob || bot.mission->af)))
    {
        // A limit break finishes its own cutscenes. MISSIONS does not have to be on for that.
        if (!(bot.mission && bot.mission->lb && limitBreaksOn()))
        {
            if (!bot.mission)
            {
                return false;
            }
            endCutscene(bot, packets, PChar, kCancelOption);
            dropTrip(bot);
            return true;
        }
    }
    if (bot.mission && bot.mission->rank && !missionRankOn())
    {
        endCutscene(bot, packets, PChar, kCancelOption);
        dropTrip(bot);
        return true;
    }

    const auto eventId = PChar->currentEvent->eventId;
    // A warp menu is answered with the teleport option. Option 0 would close it without paying.
    if (const auto warp = routeWarpOption(PChar))
    {
        endCutscene(bot, packets, PChar, *warp);
        routeWarpNote(PChar);
        return true;
    }
    // A crystal or guide the walk talked to. Option 0 is not "set home point" and not a warp.
    if (moveTouchOn() && routeTouchMenu(PChar))
    {
        endCutscene(bot, packets, PChar, 0);
        return true;
    }
    // 32001: Battlefield:onEventFinishWin (battlefield.lua:952) and BattlefieldMission:onEventFinishWin
    // (:1488) do not read the option. The mission handlers check battlefieldWin and the status.
    // 32002: onEventFinishLeave (:980) calls leaveBattlefield(1) and does not read the option.
    // 32003: onEventFinishExit (:984) leaves only when the option is 4.
    // 32004 and 32005: onEventFinishBattlefield (:990) is empty. Option 0 lets a later phase keep fighting.
    if (eventId == ms::kWinEvent || eventId == 32002 || eventId == 32003 || eventId == 32004 || eventId == 32005)
    {
        if (bot.mission && bot.mission->act == MissionAct::Bcnm)
        {
            const auto* circle = circleOfTrip(*bot.mission);
            if (circle != nullptr && !bot.mission->bcnmLogged && (eventId == ms::kWinEvent || eventId == 32002))
            {
                auto* lead = leaderChar(PChar);
                ShowInfoFmt("bots: {} {} {}", lead != nullptr ? lead->getName() : PChar->getName(), eventId == ms::kWinEvent ? "won" : "lost", circle->name);
                bot.mission->bcnmLogged = true;
                stampParty(PChar, circle->bcnmId, tick, eventId == ms::kWinEvent);
                if (bot.questAttempt != 0)
                {
                    if (eventId == ms::kWinEvent)
                    {
                        noteQuestGroupEnd(bot, questgroup::GroupEnd::Won, "battlefield");
                    }
                    else
                    {
                        noteQuestGroupEnd(bot, questgroup::GroupEnd::Lost, "battlefield");
                    }
                    releaseQuestTrusts(bot, packets, PChar);
                }
            }
        }
        const auto winOpt = eventId == ms::kWinEvent && bot.mission && bot.mission->job && bot.mission->jobWin != 0 ? bot.mission->jobWin : ms::kWinOption;
        return finishKnown(bot, packets, PChar, eventId == 32003 ? 4u : winOpt);
    }
    if (eventId == ms::kEntryEvent && !missionBcnmOn() && !(bot.mission && (bot.mission->job || bot.mission->lb)))
    {
        // Option 0 is cancel (battlefield.lua redirectEventUpdate, line 800).
        endCutscene(bot, packets, PChar, 0);
        if (bot.mission)
        {
            bot.mission->acted      = false;
            bot.mission->registered = false;
        }
        return true;
    }
    if (!bot.mission || bot.mission->act == MissionAct::Follow)
    {
        return false;
    }

    auto& trip = *bot.mission;
    if (eventId == ms::kEntryEvent)
    {
        if (trip.act != MissionAct::Bcnm)
        {
            return false;
        }
        const auto* circle = circleOfTrip(trip);
        if (circle == nullptr)
        {
            return false;
        }
        if (PChar->PBattlefield != nullptr)
        {
            if (!trip.registered)
            {
                auto* lead = leaderChar(PChar);
                ShowInfoFmt("bots: {} registers {}", lead != nullptr ? lead->getName() : bot.name, circle->name);
                trip.registered = true;
            }
            endCutscene(bot, packets, PChar, 0);
            trip.acted   = false;
            trip.actedAt = tick;
            return true;
        }
        if (!trip.registered)
        {
            const auto area = chooseArea(PChar, *circle);
            if (area == 0 || realInside(PChar))
            {
                endCutscene(bot, packets, PChar, 0);
                trip.acted = false;
                return true;
            }
            if (sendRegister(bot, packets, PChar, area, circle->menu))
            {
                trip.registered = true;
            }
        }
        if (PChar->PBattlefield != nullptr)
        {
            auto* lead = leaderChar(PChar);
            ShowInfoFmt("bots: {} registers {}", lead != nullptr ? lead->getName() : bot.name, circle->name);
            endCutscene(bot, packets, PChar, 0);
            trip.acted   = false;
            trip.actedAt = tick;
            return true;
        }
        endCutscene(bot, packets, PChar, 0);
        trip.acted      = false;
        trip.registered = false;
        return true;
    }

    // Throne Room cs 7 gives the Shadow Fragment. The win cutscene does not. Claim it even when the
    // trip still expects the battlefield event, so it is not cancelled as an unknown cutscene.
    if (eventId == 7)
    {
        const auto nation = nationId(PChar);
        if (nation <= 2 && missionLog(PChar, nation).current == 15 && missionStatus(PChar, nation) == 3 &&
            PChar->getCharVar(fmt::format("Mission[{}][15]PostBattle", nation)) == 1)
        {
            return finishKnown(bot, packets, PChar, 0);
        }
    }

    // The seam rolls gravel (43) or a broken pick (47), and the lid can refuse a full bin (20, 21).
    const bool seam = trip.expectCsid == 43 && (eventId == 47 || eventId == 51 || eventId == 53 || eventId == 32);
    const bool lid  = trip.expectCsid == 19 && (eventId == 20 || eventId == 21);
    if (trip.job && trip.expectCsid == 56 && eventId == 33)
    {
        return finishKnown(bot, packets, PChar, 0);
    }
    // Ferry, ship, the Whitegate intro, and the two Adoulin zone-ins. These open while a job
    // trip is standing or zoning, and option 0 is the finish. Hold the Mhaura departure until
    // the Al Zahbi sailing (Vanadiel hour % 8 == 4). Ending it on the other hour goes to Selbina.
    if (trip.job)
    {
        const auto zone = static_cast<uint16>(PChar->getZone());
        if (eventId == 1028 || eventId == 3000)
        {
            return finishKnown(bot, packets, PChar, 0);
        }
        if (eventId == 200 && zone == 249)
        {
            if (vanadiel_time::get_hour() % 8 != 4)
            {
                return true;
            }
            return finishKnown(bot, packets, PChar, 0);
        }
        if (eventId == 3 && zone == 261 && missionLog(PChar, 12).current == 3)
        {
            return finishKnown(bot, packets, PChar, 0);
        }
        if (eventId == 2 && zone == 256 && missionLog(PChar, 12).current == 5)
        {
            return finishKnown(bot, packets, PChar, 0);
        }
        // Brutus plays Chocobo on the Loose (Chocobo_on_the_Loose.lua progressEvent 10093) at the
        // same priority as Chocobo's Wounds accept (cs 71, option 1). The finish begins that quest
        // and does not read the option, so a cancel started it and then stopped this trip. The accept
        // stays up and talks again for 71. 601 is Gabwaleid's greeting, Rugiette in Port San d'Oria,
        // or Meuneille's rental menu. Option 0 confirms that rental (rental_chocobo.lua). A step
        // that expects 601 uses its own option below. A chocobo hop already priced option 0, and
        // talkAt can reach here before routeServiceOption, so that hop is finished with its option.
        // Any other 601 is cancelled so it does not rent, and the trip stays. The feed rows still
        // expect 57, 58, 99, 59, 60, 64.
        // 10093 is Brutus in Upper Jeuno. 601 is Gabwaleid in Selbina, Rugiette in Port San d'Oria,
        // or Meuneille in Southern San d'Oria. The same ids in another zone are not these steps.
        if (eventId == 10093 && PChar->getZone() == xi::ZoneId::UpperJeuno)
        {
            return finishKnown(bot, packets, PChar, 0);
        }
        // FAMCAP (JOBQUEST_NOPATH_FIX): Morjean's first talk plays his DefaultActions greeting 601 (no finish handler),
        // the next one the Holy Crest cs 65 or 62 (bot_job_nopath.h). The greeting is cancelled as before and the same
        // talk is sent once more instead of stopping the trip.
        if (jobquestNopathFixOn() && !trip.lb && !trip.af && !trip.subjob && PChar->currentEvent->targetEntity != nullptr &&
            jobnopath::defaultGreetingRetalk(static_cast<uint16>(PChar->getZone()), PChar->currentEvent->targetEntity->id, static_cast<uint16>(eventId),
                                             trip.expectCsid, trip.defaultRetalks))
        {
            ++trip.defaultRetalks;
            ShowInfoFmt("bots: {} talks again: cutscene {} is {}'s greeting", bot.name, eventId, PChar->currentEvent->targetEntity->getName());
            endCutscene(bot, packets, PChar, kCancelOption);
            trip.acted          = false;
            trip.actedAt        = {};
            trip.looked         = false;
            trip.talkWaitLogged = false;
            return true;
        }
        if (eventId == 601 && trip.expectCsid != 601 &&
            (PChar->getZone() == xi::ZoneId::Selbina || PChar->getZone() == xi::ZoneId::PortSanDoria ||
             PChar->getZone() == xi::ZoneId::SouthernSanDoria))
        {
            if (const auto service = routeServiceOption(PChar))
            {
                return finishKnown(bot, packets, PChar, *service);
            }
            return finishKnown(bot, packets, PChar, kCancelOption);
        }
        if (trip.jobQuiz && trip.expectCsid != 0 && eventId == trip.expectCsid)
        {
            static constexpr uint32 answers[] = { 2, 6, 9, 12, 13, 18, 21, 24, 26, 30 };
            if (trip.jobSeq < 10)
            {
                endCutscene(bot, packets, PChar, answers[trip.jobSeq], static_cast<uint16>(GP_CLI_COMMAND_EVENTEND_MODE::UpdatePending));
                ++trip.jobSeq;
                return true;
            }
            if (trip.jobSeq == 10)
            {
                endCutscene(bot, packets, PChar, 40, static_cast<uint16>(GP_CLI_COMMAND_EVENTEND_MODE::UpdatePending));
                ++trip.jobSeq;
                return true;
            }
            return finishKnown(bot, packets, PChar, trip.option);
        }
    }
    if (trip.expectCsid != 0 && (eventId == trip.expectCsid || seam || lid))
    {
        if (trip.jobUpdate && !trip.jobUpdated)
        {
            endCutscene(bot, packets, PChar, trip.option, static_cast<uint16>(GP_CLI_COMMAND_EVENTEND_MODE::UpdatePending));
            trip.jobUpdated = true;
            return true;
        }
        if (trip.rank)
        {
            bot.rankSignet = true;
        }
        return finishKnown(bot, packets, PChar, trip.option);
    }
    if (trip.acted && trip.expectCsid != 0 && eventId != trip.expectCsid)
    {
        endCutscene(bot, packets, PChar, kCancelOption);
        stopTrip(bot, tick, fmt::format("cutscene {} unknown", eventId));
        return true;
    }
    return false;
}

void noteTrustrc(Bot& bot, const uint8 state, const char* what)
{
    if (!questTrustsOn() || what == nullptr || what[0] == '\0' || bot.trustRc == state)
    {
        return;
    }
    bot.trustRc = state;
    ShowInfoFmt("bots: trustrc {} {}", bot.name, what);
}

namespace
{

// The talk was sent and nothing opened. Two more tries, then the trip stops. Switches off keep the single try.
auto eventMissed(Bot& bot, const timer::time_point tick, MissionTrip& trip) -> bool
{
    if (moveMissionsOn() && trip.talkTries < 2)
    {
        ++trip.talkTries;
        ShowInfoFmt("bots: {} retries talk ({})", bot.name, trip.talkTries);
        trip.acted          = false;
        trip.actedAt        = {};
        trip.looked         = false;
        trip.talkWaitLogged = false;
        return true;
    }
    stopTrip(bot, tick, "event not started");
    return true;
}

// Fully zoned, and within the 6 yalm talk range when this step has an NPC. Empty when the talk should wait.
auto talkTarget(CCharEntity* PChar, const uint32 npc, const uint16 targid) -> const CBaseEntity*
{
    if (PChar == nullptr || !usable(PChar))
    {
        return nullptr;
    }
    if (npc == 0)
    {
        return PChar;
    }
    const auto* entity = PChar->GetEntity(targid, TYPE_NPC);
    if (entity == nullptr || entity->id != npc || distance(PChar->loc.p, entity->loc.p) > 6.0f)
    {
        return nullptr;
    }
    return entity;
}

// A pool party takes its turn. Anyone else still waits the old way, with no new line.
// A lower ticket that never moves on gives up after the same minute a real player does.
auto waitNpcQueue(Bot& bot, CCharEntity* PChar, const position_t& at, MissionTrip& trip, const uint32 npc, const uint16 targid, const timer::time_point tick) -> bool
{
    if (!poolErrandBot(bot))
    {
        return otherBotNear(PChar, at);
    }
    const auto place = npcQueuePlace(PChar, at);
    if (place <= 0)
    {
        trip.queueLogged = false;
        trip.queueAt     = 0;
        trip.queueSince  = {};
        return false;
    }
    if (trip.queueSince == timer::time_point{})
    {
        trip.queueSince = tick;
    }
    else if (tick - trip.queueSince >= kPlayerWait)
    {
        backoff(bot, tick);
        return true;
    }
    const auto shown = static_cast<uint8>(std::min(place, 255));
    if (!trip.queueLogged || trip.queueAt != shown)
    {
        trip.queueLogged = true;
        trip.queueAt     = shown;
        const char* name = "npc";
        if (const auto* entity = PChar->GetEntity(targid, TYPE_NPC); entity != nullptr && entity->id == npc && !entity->getName().empty())
        {
            name = entity->getName().c_str();
        }
        ShowInfoFmt("bots: {} waits for {} (queue {})", bot.name, name, place);
    }
    return true;
}

auto talkAt(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const position_t& at, const uint32 npc, const uint16 targid, const ms::Fact& fact, const bool trade) -> bool
{
    auto& trip = *bot.mission;
    if (realPlayerNear(PChar, at) || (fact.kind == ms::Kind::Bcnm && playerRegistering(PChar, at)))
    {
        if (trip.playerAt == timer::time_point{})
        {
            trip.playerAt = tick;
        }
        else if (tick - trip.playerAt >= kPlayerWait)
        {
            backoff(bot, tick);
            return true;
        }
        return true;
    }
    trip.playerAt = {};
    // A talk already sent, or a cutscene already open, has to finish. A later arrival must not freeze it.
    if (!trip.acted && !PChar->isInEvent() && waitNpcQueue(bot, PChar, at, trip, npc, targid, tick))
    {
        return true;
    }
    // Arriving mid-zone, or talking from past 6 yalms, is dropped by the server and the event never starts.
    // That wait is not a missed talk. Counting it used up both retries before a talk was sent, so the
    // stop was the first line and the retry never logged.
    if (moveMissionsOn())
    {
        if (!usable(PChar))
        {
            if (!trip.talkWaitLogged)
            {
                trip.talkWaitLogged = true;
                ShowInfoFmt("bots: {} waits to talk (zone)", bot.name);
            }
            return true;
        }
        const auto* entity = talkTarget(PChar, npc, targid);
        if (entity == nullptr)
        {
            if (npc != 0)
            {
                if (const auto* far = PChar->GetEntity(targid, TYPE_NPC); far != nullptr && far->id == npc && distance(PChar->loc.p, far->loc.p) > 6.0f)
                {
                    if (!trip.talkWaitLogged)
                    {
                        trip.talkWaitLogged = true;
                        ShowInfoFmt("bots: {} waits to talk (range)", bot.name);
                    }
                    walkTo(PChar, far->loc.p, kStand, tick, "mission");
                    return true;
                }
            }
            if (trip.actedAt == timer::time_point{})
            {
                trip.actedAt = tick;
            }
            else if (tick - trip.actedAt > kEventWait)
            {
                return eventMissed(bot, tick, trip);
            }
            return true;
        }
        trip.talkWaitLogged = false;
    }
    if (!trip.acted)
    {
        trip.expectCsid = fact.csid;
        trip.option     = fact.option;
        // A new quiz event starts numCorrect at 0. jobSeq survives a cancel, a zone, or a missed talk.
        if (trip.jobQuiz)
        {
            trip.jobSeq = 0;
        }
        if (trade && !sendTrade(bot, packets, PChar, npc, targid, fact))
        {
            // S415 R52 (4): nothing was sent (a worn piece came off, or the items are gone). Not acted: the trade is sent
            // on a later tick; the same 30 s clock as a missed talk bounds the wait.
            if (trip.actedAt == timer::time_point{})
            {
                trip.actedAt = tick;
            }
            else if (tick - trip.actedAt > kEventWait)
            {
                return eventMissed(bot, tick, trip);
            }
            return true;
        }
        if (!trade)
        {
            sendTalk(bot, packets, npc, targid);
        }
        trip.acted   = true;
        trip.actedAt = tick;
        if (PChar->isInEvent() && PChar->currentEvent != nullptr)
        {
            return missionFinish(bot, packets, PChar, tick);
        }
        return true;
    }
    if (tick - trip.actedAt > kEventWait)
    {
        // A fossil rock, the output lever, and a telepoint trade do not open a cutscene. Retry the same step.
        if (fact.quiet != 0 || fact.kind == ms::Kind::Crystal || fact.kind == ms::Kind::Rock)
        {
            trip.acted = false;
            return true;
        }
        return eventMissed(bot, tick, trip);
    }
    return true;
}

auto walkNpc(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, const uint16 zone, const position_t& npcAt, const uint32 npc, const bool trade) -> bool
{
    auto& trip = *bot.mission;
    // The Aurastone is behind the Qulun door. travel() onto it would skip the door, so stop here
    // until the rosary and the necklace are already held. Do not log "mission stopped".
    // MISSION_BEADEAUX walks those quests as earlier facts, so this is the path with that switch off,
    // and the path when the Silver Bell is missing and the quests cannot be accepted.
    if (fact.gate == 7 && (!hasKi(PChar, ms::kKiRosary) || !hasKi(PChar, ms::kKiNecklace)))
    {
        ShowInfoFmt("bots: {} mission blocked: Qulun Dome door (needs Beadeaux quests)", bot.name);
        if (bot.mission && bot.mission->lb && bot.lbStop.empty())
        {
            bot.lbStop = "door";
        }
        dropTrip(bot);
        bot.missionNext = tick + std::chrono::hours(1);
        return true;
    }
    // Castle Oztroja's trap handle opens on an even Vanadiel day. Wait and try the same step again.
    if (fact.gate == 6 && vanadiel_time::get_yearday() % 2 != 0)
    {
        if (!trip.farmNoted)
        {
            ShowInfoFmt("bots: {} mission waiting on oztroja trap", bot.name);
            trip.farmNoted = true;
        }
        return true;
    }
    trip.expectCsid = fact.csid;
    trip.option     = fact.option;
    auto        within = fact.stand > 0.f ? fact.stand : (fact.gate == 6 ? 0.8f : kStand);
    position_t  at     = npcAt;
    if (const auto* spot = npcReachFixOn() ? npcreach::standFor(npc) : nullptr; spot != nullptr)
    {
        at     = spotAt(spot->x, spot->y, spot->z);
        within = spot->within;
    }
    const auto* map   = mapFor(zone);
    const auto  step  = map != nullptr ? approachMap(bot, packets, PChar, tick, *map, at) : goTo(bot, packets, PChar, tick, zone, at, within);
    if (step != Step::Arrived)
    {
        return true;
    }
    // A grouped artifact pop stands on the point until the party is close. onArtifact clears afGather when it may click.
    if (trip.af && trip.afGather)
    {
        return true;
    }
    if (npc != 0 && !resolveNpc(trip, PChar, npc))
    {
        stopTrip(bot, tick, "NPC not found");
        return true;
    }
    const auto where = npc != 0 ? trip.at : at;
    const auto id    = npc != 0 ? trip.npcId : PChar->id;
    const auto targ  = npc != 0 ? trip.targid : PChar->targid;
    return talkAt(bot, packets, PChar, tick, where, id, targ, fact, trade);
}

auto walkGuard(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    auto* guard = chooseGuard(*bot.mission, PChar, fact.nation);
    if (guard == nullptr)
    {
        stopTrip(bot, tick, "NPC not found");
        return true;
    }
    ms::Fact asNpc = fact;
    asNpc.csid     = guardCs(*guard, fact.role);
    const bool trade = fact.kind == ms::Kind::GuardTrade || (fact.role == ms::Role::Finish && guard->finishTrade != 0);
    return walkNpc(bot, packets, PChar, tick, asNpc, guard->zone, spotAt(guard->x, guard->y, guard->z), guard->npc, trade);
}

// GEYSER_STEP_FIX: a trigger area's approach point on the mesh of the zone PChar is in. One search per area, then kept: the
// mesh does not change. No mesh near it: the point as it is. Empty: the search waits for the path budget.
auto areaApproach(CCharEntity* PChar, const ms::Fact& fact, const position_t& raw) -> std::optional<position_t>
{
    static std::map<std::tuple<uint16, float, float>, position_t> known;
    const auto key = std::make_tuple(fact.zone, fact.x, fact.z);
    if (const auto it = known.find(key); it != known.end())
    {
        return it->second;
    }
    const auto snap = snapToMesh(PChar->loc.zone, raw, MeshSnapOpt{
        .maxFlat = questgroup::kAreaSnap,
        .maxY    = 4.0f,
    });
    if (snap.take == MeshSnapTake::Later)
    {
        return std::nullopt;
    }
    const auto at = snap.take == MeshSnapTake::Point ? snap.point : raw;
    known.emplace(key, at);
    return at;
}

auto walkArea(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    auto& trip = *bot.mission;
    trip.expectCsid = fact.csid;
    trip.option     = fact.option;
    const bool fix     = geyserStepFixOn();
    const bool inZone  = PChar->loc.zone != nullptr && !zoning(PChar) && PChar->getZone() == static_cast<xi::ZoneId>(fact.zone);
    auto       outside = spotAt(fact.x, fact.y, fact.z + questgroup::kAreaBack);
    if (!trip.registered)
    {
        if (fix && inZone)
        {
            const auto at = areaApproach(PChar, fact, outside);
            if (!at)
            {
                return true;
            }
            outside = *at;
        }
        const auto step = goTo(bot, packets, PChar, tick, fact.zone, outside, kStand);
        if (step == Step::Arrived)
        {
            trip.registered = true;
            trip.actedAt    = {};
        }
        return true;
    }
    const bool walksIn = questgroup::areaWalksIn(fix, inZone, distance(PChar->loc.p, spotAt(fact.x, fact.y, fact.z)));
    if (!walksIn && goTo(bot, packets, PChar, tick, fact.zone, spotAt(fact.x, fact.y, fact.z), kStand) != Step::Arrived)
    {
        return true;
    }
    if (moveMissionsOn() && !usable(PChar))
    {
        return true;
    }
    // S415 R52 (4, bug fix, no switch): goTo arrives within kStand (4 yalms), but a trigger area can be far smaller
    // (Dangruf Wadi's I-8 geyser for Bastok 1-2 is a 0.8 x 1.2 yalm box around this point). The bot stood beside it, the
    // zone's CheckTriggerAreas never fired event 10, and the step ended "event not started" after two retries. Step onto
    // the point itself (flat); the retry clock below still bounds the attempt.
    if (const auto point = spotAt(fact.x, fact.y, fact.z); distance(PChar->loc.p, point, true) > questgroup::kAreaStand)
    {
        if (walksIn)
        {
            moveToward(PChar, point, questgroup::kAreaStep, tick); // no guardWalk: no ring slot. The clock below bounds this leg
        }
        else
        {
            walkTo(PChar, point, questgroup::kAreaStep, tick, "mission");
        }
    }
    if (trip.actedAt == timer::time_point{})
    {
        trip.actedAt = tick;
        trip.acted   = true;
    }
    else if (tick - trip.actedAt > kEventWait)
    {
        // S415 R52 (4): a retry walks back out to the approach point and in again (the zone starts the event on entry
        // only). Cleared before eventMissed: its stop resets the trip.
        if (fix)
        {
            ShowInfoFmt("bots: {} area step {}: no event, stood at {:.1f},{:.1f},{:.1f} ({:.2f} from the point)", bot.name, fact.name, PChar->loc.p.x,
                        PChar->loc.p.y, PChar->loc.p.z, distance(PChar->loc.p, spotAt(fact.x, fact.y, fact.z), true));
        }
        trip.registered = false;
        return eventMissed(bot, tick, trip);
    }
    return true;
}

auto walkZoneIn(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    auto& trip = *bot.mission;
    trip.expectCsid = fact.csid;
    trip.option     = fact.option;
    const auto dest = static_cast<xi::ZoneId>(fact.zone);
    const auto at   = spotAt(fact.x, fact.y, fact.z);
    if (battlefieldMap(dest))
    {
        if (PChar->getZone() == dest)
        {
            // The win already setPos here. Zoning again would skip the cutscene the zone-in starts.
            trip.leftAt = {};
            if (PChar->isInEvent() && PChar->currentEvent != nullptr)
            {
                return missionFinish(bot, packets, PChar, tick);
            }
            if (moveMissionsOn() && !usable(PChar))
            {
                return true;
            }
            if (trip.actedAt == timer::time_point{})
            {
                trip.actedAt = tick;
                trip.acted   = true;
            }
            else if (tick - trip.actedAt > kEventWait)
            {
                return eventMissed(bot, tick, trip);
            }
            return true;
        }
        const auto* map = mapFor(fact.zone);
        if (map == nullptr)
        {
            stopTrip(bot, tick, "no path");
            return true;
        }
        approachMap(bot, packets, PChar, tick, *map, at);
        return true;
    }
    // S415 R52 (4, bug fix, no switch): Bastok 3-1's Pashhow cutscene (11) plays only on a zone-in from Beadeaux
    // (3_1_The_Four_Musketeers.lua onZoneIn: prevZone == BEADEAUX). A bot anywhere else walks into Beadeaux first and
    // crosses back; one already in Pashhow from another zone does not travel() in place (prevZone would be Pashhow).
    constexpr auto kBeadeaux    = static_cast<xi::ZoneId>(147);
    const bool     viaBeadeaux  = fact.nation == 1 && fact.zone == 109 && fact.csid == 11;
    // S415 R52c (review 4, agy R52 #5): only a zone-in from Beadeaux made on this try counts; a prevzone left from an
    // earlier walk (or the last try) would skip the walk and never start the cutscene.
    if (viaBeadeaux && PChar->getZone() == kBeadeaux)
    {
        trip.beadeauxIn = true;
    }
    const bool     fromBeadeaux = trip.beadeauxIn && PChar->getZone() == dest && PChar->loc.prevzone == kBeadeaux;
    if (viaBeadeaux && !zoning(PChar) && PChar->getZone() != kBeadeaux && !fromBeadeaux)
    {
        goTo(bot, packets, PChar, tick, 147, spotAt(-297.0f, 1.0f, 96.0f), 20.0f); // Beadeaux's Pashhow entrance (bastok 3-1 beadeaux)
        return true;
    }
    if (viaBeadeaux && fromBeadeaux)
    {
        trip.looked = true;
    }
    if (!trip.looked)
    {
        // onZoneIn is what starts the cutscene, including for a bot already standing in the zone.
        if (battlefieldMap(dest) || (at.x == 0.0f && at.z == 0.0f))
        {
            stopTrip(bot, tick, "no path");
            return true;
        }
        // Already there, or walking is off: one travel so onZoneIn runs.
        // From another zone the line crossing is the zone-in, so this does not travel.
        if (PChar->getZone() == dest || !moveMissionsOn())
        {
            travel(PChar, dest, at, "mission");
            trip.looked  = true;
            trip.leftAt  = tick;
            trip.actedAt = {};
            if (PChar->isInEvent() && PChar->currentEvent != nullptr)
            {
                return missionFinish(bot, packets, PChar, tick);
            }
            return true;
        }
        trip.looked = true;
    }
    if (zoning(PChar))
    {
        if (trip.leftAt != timer::time_point{} && tick - trip.leftAt > kEventWait)
        {
            stopTrip(bot, tick, "no path");
        }
        return true;
    }
    if (PChar->getZone() != dest)
    {
        goTo(bot, packets, PChar, tick, fact.zone, at, kStand);
        return true;
    }
    trip.leftAt = {};
    if (moveMissionsOn() && !usable(PChar))
    {
        return true;
    }
    if (trip.actedAt == timer::time_point{})
    {
        trip.actedAt = tick;
        trip.acted   = true;
    }
    else if (tick - trip.actedAt > kEventWait)
    {
        trip.beadeauxIn = false; // S415 R52c: a retry walks out to Beadeaux and back in
        return eventMissed(bot, tick, trip);
    }
    return true;
}

auto gizmoRow(const ms::Fact& fact, CCharEntity* PChar) -> const ms::Gizmo*
{
    const auto value = charVar(PChar, fact);
    if (fact.kind == ms::Kind::Gizmo)
    {
        if (value < 1 || value > static_cast<int32>(std::size(ms::kInnerGizmos)))
        {
            return nullptr;
        }
        return &ms::kInnerGizmos[static_cast<std::size_t>(value - 1)];
    }
    if (value < 0 || value >= static_cast<int32>(std::size(ms::kOuterGizmos)))
    {
        return nullptr;
    }
    return &ms::kOuterGizmos[static_cast<std::size_t>(value)];
}

auto walkGizmo(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    const auto* row = gizmoRow(fact, PChar);
    if (row == nullptr)
    {
        return true;
    }
    ms::Fact asNpc = fact;
    asNpc.csid     = fact.kind == ms::Kind::CollectOrbs ? row->cs2 : row->cs;
    return walkNpc(bot, packets, PChar, tick, asNpc, static_cast<uint16>(row->zone), spotAt(row->x, row->y, row->z), row->npc, false);
}

void armCircleDoor(Bot& bot, CCharEntity* PChar)
{
    const auto* circle = circleInZone(static_cast<uint16>(PChar->getZone()));
    if (circle == nullptr)
    {
        return;
    }
    auto* entity = zoneutils::GetEntity(circle->entry, TYPE_NPC);
    if (entity == nullptr || entity->loc.zone == nullptr || entity->getZone() != PChar->getZone())
    {
        return;
    }
    bot.entranceId     = entity->id;
    bot.entranceTargid = entity->targid;
}

auto clearedHere(const std::vector<Peer>& peers, CCharEntity* self, const Circle& circle) -> int
{
    int  count = 0;
    auto add   = [&](CCharEntity* who) {
        if (who != nullptr && static_cast<uint16>(who->getZone()) == circle.zone && mayEnter(who, circle) && !levelBlocked(who, circle))
        {
            ++count;
        }
    };
    add(self);
    for (const auto& peer : peers)
    {
        if (peer.ch != self)
        {
            add(peer.ch);
        }
    }
    return count;
}

auto stillOutside(const std::vector<Peer>& peers, CCharEntity* self, const Circle& circle) -> bool
{
    for (const auto& peer : peers)
    {
        if (peer.ch == self || !peer.alive || static_cast<uint16>(peer.ch->getZone()) == circle.zone)
        {
            continue;
        }
        if (mayEnter(peer.ch, circle) && !levelBlocked(peer.ch, circle))
        {
            return true;
        }
    }
    return false;
}

auto stillAtDoor(const std::vector<Peer>& peers, CCharEntity* self, const Circle& circle) -> bool
{
    for (const auto& peer : peers)
    {
        if (peer.ch == self || static_cast<uint16>(peer.ch->getZone()) != circle.zone || peer.ch->PBattlefield != nullptr)
        {
            continue;
        }
        if (mayEnter(peer.ch, circle) && !levelBlocked(peer.ch, circle))
        {
            return true;
        }
    }
    return false;
}

auto walkExit(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, const Circle& circle) -> bool
{
    auto&       trip = *bot.mission;
    const ExitNpc* best = nullptr;
    float       bestD = 0.0f;
    for (const auto& row : circle.exits)
    {
        if (row.npc == 0)
        {
            continue;
        }
        const auto dist = distance(PChar->loc.p, spotAt(row.x, row.y, row.z));
        if (best == nullptr || dist < bestD)
        {
            best  = &row;
            bestD = dist;
        }
    }
    if (best == nullptr)
    {
        return true;
    }
    if (!resolveNpc(trip, PChar, best->npc))
    {
        return true;
    }
    ms::Fact menu = fact;
    menu.kind     = ms::Kind::Npc;
    menu.csid     = 32003;
    menu.option   = 4;
    menu.quiet    = 0;
    return talkAt(bot, packets, PChar, tick, trip.at, trip.npcId, trip.targid, menu, false);
}

auto partyFormedByTrusts(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->IsFormedByTrusts();
}

// A real party counts. A party of trusts does not, unless a trust is actually out: that body is the help.
auto trustBodies(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    const bool realParty = !questgroup::partyCountsAsSolo(questTrustsOn(), PChar->PParty != nullptr, partyFormedByTrusts(PChar));
    return realParty || (questTrustsOn() && !PChar->PTrusts.empty());
}

auto battlefieldIdOf(const CCharEntity* PChar) -> uint16
{
    if (PChar == nullptr || PChar->PBattlefield == nullptr)
    {
        return 0;
    }
    return PChar->PBattlefield->GetID();
}

auto advanceTrustCasts(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool;

auto knowsTrustSpell(CCharEntity* PChar) -> bool;

auto beginTrustCall(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, const bool inBattlefield,
                    const uint16 bcnmId, const uint16 zone, const bool startQuest) -> bool;

auto fightCircle(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, const std::vector<Peer>& peers, const Circle& circle) -> bool
{
    auto& trip   = *bot.mission;
    auto* field  = PChar->PBattlefield;
    if (field->GetStatus() == BATTLEFIELD_STATUS_LOST)
    {
        return walkExit(bot, packets, PChar, tick, fact, circle);
    }
    // Maat's win cutscene has already run. The exit is the same burning circle the other battlefields use.
    // A leftover target must not keep the bot standing in the arena.
    if (field->GetStatus() == BATTLEFIELD_STATUS_WON && bot.mission && bot.mission->lb && !PChar->isInEvent())
    {
        dropFocus(bot);
        return walkExit(bot, packets, PChar, tick, fact, circle);
    }
    if (field->GetStatus() != BATTLEFIELD_STATUS_WON && stillAtDoor(peers, PChar, circle) && trip.actedAt != timer::time_point{} && tick - trip.actedAt < kEntryGrace)
    {
        return true;
    }
    // The cast is inside the battlefield. A summon outside is cleared on entry, and a deny out there must not stick.
    if (questTrustsOn())
    {
        if (advanceTrustCasts(bot, packets, PChar, tick, fact))
        {
            return true;
        }
        const auto bcnm   = field->GetID();
        const auto zone   = static_cast<uint16>(PChar->getZone());
        const int  floor  = soloBattlefieldFloor(bcnm, zone);
        const bool runner = trip.job || trip.subjob || trip.lb;
        if (soloBattlefieldRefused(trustBodies(PChar), runner, static_cast<int>(PChar->GetMLevel()), floor))
        {
            if (!bot.trustTried && trustpick::battlefieldAllows(bcnm, zone) &&
                beginTrustCall(bot, packets, PChar, tick, fact, true, bcnm, zone, false))
            {
                return true;
            }
            // A filled cast list is this entry's fight. Trusts dying empties PTrusts and the floor
            // refuses again; walking out then records a loss. Hate or the party-join delay leaves
            // trustTried clear and the spell known, so the next tick tries the cast again.
            const bool engaged = fighting(PChar) || bot.focusTarget != 0 || field->GetStatus() == BATTLEFIELD_STATUS_WON || PChar->isInEvent();
            if (!engaged && bot.trustListN == 0 && (bot.trustTried || !knowsTrustSpell(PChar)))
            {
                return walkExit(bot, packets, PChar, tick, fact, circle);
            }
        }
    }
    if (fighting(PChar) || bot.focusTarget != 0)
    {
        return false;
    }
    if (field->GetStatus() == BATTLEFIELD_STATUS_WON)
    {
        return true;
    }
    CMobEntity* pick = nullptr;
    field->ForEachEnemy([&](CMobEntity* mob) {
        if (pick != nullptr || mob == nullptr || mob->isDead() || mob->PAI == nullptr || !mob->PAI->IsSpawned() || mob->getZone() != PChar->getZone())
        {
            return;
        }
        pick = mob;
    });
    if (pick != nullptr)
    {
        bot.focusTarget = pick->id;
        return true;
    }
    return true;
}

// S415 R52 (3) QUEST_GROUPS: a pool bot's nation step that stopped too hard solo is gated (bot_quest_group.h). The
// gate holds the step while the bot is alone and under the level it needs (the goal ladder levels it meanwhile), and
// the lowest-id bot gated on the same step invites the others through the invite queue when a group can take it.
// S415 R52c (review 3): the end of a quest death guard's 2 h backoff per bot (noteErrandDeath). A gate that opens resets
// missionNext to this, never below it.
auto questDeathHold() -> std::map<uint32, timer::time_point>&
{
    static std::map<uint32, timer::time_point> rows;
    return rows;
}

auto msOf(const timer::time_point at) -> std::int64_t
{
    return static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(at.time_since_epoch()).count());
}

// S415 R52c (review 3): the gate opened (the level, a group, a grant): the step may be tried now, unless a death guard
// still holds it.
void reopenStep(Bot& bot, const timer::time_point tick)
{
    timer::time_point held{};
    if (const auto it = questDeathHold().find(bot.charId); it != questDeathHold().end())
    {
        if (it->second > tick)
        {
            held = it->second;
        }
        else
        {
            questDeathHold().erase(it);
        }
    }
    bot.missionNext = questgroup::reopenAt(msOf(tick), msOf(held)) != 0 ? held : timer::time_point{};
    bot.missionFailUntil = bot.missionNext; // only the death hold is left
}

void clearQuestGate(Bot& bot)
{
    bot.gateNeed   = 0;
    bot.gateKind   = 0;
    bot.gateFact   = 0xFFFF;
    bot.gateSince  = {};
    bot.gateLookAt = {};
    bot.gateZone   = 0;
    bot.gateTarget = 0;
}

void armQuestGate(Bot& bot, CCharEntity* PChar, const ms::Fact& fact, const questgroup::GateKind kind, const int floorOrMob, const timer::time_point tick,
                  const uint16 zone, const uint32 target)
{
    if (!questGroupsOn() || !bot.mission || !poolErrandBot(bot) || PChar == nullptr)
    {
        return;
    }
    // A party of trusts is still solo. Switch off: any party skips the gate, as before.
    // QUEST_FIGHT_FIX: a party with no other PC (a leftover one, trusts joined later) is solo too.
    const bool soloGate = questFightFixOn() ? otherPcs(PChar) == 0
                                            : questgroup::partyCountsAsSolo(questTrustsOn(), PChar->PParty != nullptr, partyFormedByTrusts(PChar));
    if (!soloGate)
    {
        return;
    }
    const auto& trip = *bot.mission;
    if (trip.job || trip.subjob || trip.lb || trip.rank || trip.af) // Grok AF1: an artifact step is not a nation gate
    {
        return;
    }
    const auto index = factIndex(&fact);
    if (index == 0xFFFF)
    {
        return;
    }
    const int  level = static_cast<int>(PChar->GetMLevel());
    const auto need  = questgroup::needLevel(kind, level, floorOrMob);
    const bool same  = bot.gateNeed != 0 && bot.gateFact == index && bot.gateNation == trip.nation;
    bot.gateNeed     = static_cast<uint8>(need);
    bot.gateKind     = static_cast<uint8>(kind);
    bot.gateNation   = trip.nation;
    bot.gateFact     = index;
    bot.gateLookAt   = {};
    bot.gateZone     = zone;
    bot.gateTarget   = target;
    if (!same)
    {
        bot.gateSince = tick;
        // trip.mission is never written (it stays 0). The fact's mission is the one the invite line already prints.
        uint8 missionNo = trip.mission;
        if (questGroupsFixOn())
        {
            missionNo = fact.mission;
        }
        ShowInfoFmt("bots: {} quest gate: {} {} {} needs lv {} (now {}): levels first or groups up", bot.name, nationWord(trip.nation), missionNo,
                    questgroup::gateWord(kind), need, level);
    }
}

// S415 R52c: per gated bot, the next questGroupTick run (kGateTickMs), the next farm grant try (kGrantRetryMs), whether
// the full-inventory line was logged for this gate, and the bots it invited (kReinviteMs).
struct GateClock
{
    timer::time_point                   nextRun{};
    timer::time_point                   nextGrant{};
    timer::time_point                   since{}; // the gate these rows belong to (gateSince)
    bool                                fullSaid{};
    std::map<uint32, timer::time_point> invited;
};

auto gateClocks() -> std::map<uint32, GateClock>&
{
    static std::map<uint32, GateClock> rows;
    return rows;
}

// A cold cache stays cold when loadFoot is false. The shard offer runs on the map tick and must not load zone lines.
auto footPair(const xi::ZoneId from, const xi::ZoneId to, const bool loadFoot) -> bool
{
    if (from == to)
    {
        return true;
    }
    if (!loadFoot && !footReachCached(from))
    {
        return false;
    }
    return onFootWithinCap(from, to);
}

// Expired rows do not count. The tick erases them; a read from the shard leaves them in the map.
// A clock from an older gate (since does not match) is not this gate's reinvite list. The tick resets that clock
// before it searches; the shard can look first, and must not treat the old rows as held.
auto inviteHeld(const uint32 selfId, const uint32 otherId, const timer::time_point tick, const timer::time_point gateSince) -> bool
{
    const auto& clocks = gateClocks();
    const auto row = clocks.find(selfId);
    if (row == clocks.end() || row->second.since != gateSince)
    {
        return false;
    }
    const auto it = row->second.invited.find(otherId);
    if (it == row->second.invited.end())
    {
        return false;
    }
    return tick - it->second < std::chrono::milliseconds(questgroup::kReinviteMs);
}

enum class GateStop : uint8
{
    None,
    Artifact,
    Expired,
    Moved,
};

// The exits questGroupTick and the shard share. readStep false does not read the mission log, so a throttled tick stays cheap.
auto questGateStop(const Bot& bot, const CCharEntity* PChar, const timer::time_point tick, const bool readStep) -> GateStop
{
    if (afq::isAfGate(bot.gateFact))
    {
        return GateStop::Artifact;
    }
    const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(tick - bot.gateSince).count();
    if (since >= questgroup::kGateMs)
    {
        return GateStop::Expired;
    }
    if (!readStep)
    {
        return GateStop::None;
    }
    if (PChar == nullptr)
    {
        return GateStop::Moved;
    }
    const auto* step = nextFact(const_cast<CCharEntity*>(PChar), bot.gateNation);
    if (step == nullptr || factIndex(step) != bot.gateFact)
    {
        return GateStop::Moved;
    }
    return GateStop::None;
}

// The same free rows questGroupTick searches. The walk is judged from the higher id's zone to the lower id's, so both
// bots of a pair agree on whether the other is free.
auto groupSearchRows(const Bot& bot, const CCharEntity* PChar, const timer::time_point tick, const bool loadFoot) -> std::vector<questgroup::GateRow>
{
    std::vector<questgroup::GateRow> rows;
    auto* online = tickBots();
    if (online == nullptr || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return rows;
    }
    const auto here = PChar->getZone();
    for (const auto& other : *online)
    {
        const bool stuck = questGroupsFixOn() && (bot.gateKind == static_cast<uint8>(questgroup::GateKind::Battlefield) ||
                                                  bot.gateKind == static_cast<uint8>(questgroup::GateKind::Fight));
        const auto selfKey = questgroup::fightKey(bot.gateKind, bot.gateZone, bot.gateTarget);
        const auto otherKey = questgroup::fightKey(other.gateKind, other.gateZone, other.gateTarget);
        if (other.gateNeed == 0 || other.haremBot || !poolErrandBot(other))
        {
            continue;
        }
        if (stuck)
        {
            if (selfKey == 0 || otherKey != selfKey)
            {
                continue;
            }
        }
        else if (other.gateFact != bot.gateFact || other.gateNation != bot.gateNation)
        {
            continue;
        }
        auto* ch = other.entity();
        if (ch == nullptr || ch->loc.zone == nullptr)
        {
            continue;
        }
        auto walkable = ch->getZone() == here;
        if (!walkable && other.charId > bot.charId)
        {
            walkable = footPair(ch->getZone(), here, loadFoot);
        }
        else if (!walkable)
        {
            walkable = footPair(here, ch->getZone(), loadFoot);
        }
        questgroup::GateRow row;
        row.id     = other.charId;
        row.nation = other.gateNation;
        row.fact   = other.gateFact;
        row.level  = static_cast<int>(ch->GetMLevel());
        row.fight  = otherKey;
        row.entry  = 0;
        if (other.gateKind == static_cast<uint8>(questgroup::GateKind::Battlefield))
        {
            row.entry = questgroup::battlefieldEntryLevel(static_cast<uint16>(other.gateTarget), other.gateZone);
        }
        const auto held = other.charId != bot.charId && inviteHeld(bot.charId, other.charId, tick, bot.gateSince);
        // A stuck fight counts a bot that is still on the retry, wherever it is standing. A farm keeps the old free row.
        if (stuck)
        {
            // Inside a battlefield or a cutscene is not free to invite. A trust party is still a party until it disbands.
            row.free = ch->PParty == nullptr && ch->InvitePending.entity.UniqueNo == 0 && !other.withPlayer && !charZoning(ch) && !cohortErrand(other) && !held &&
                       ch->PBattlefield == nullptr && !ch->isInEvent();
        }
        else
        {
            row.free = ch->PParty == nullptr && ch->InvitePending.entity.UniqueNo == 0 && !other.withPlayer && !charZoning(ch) && !cohortErrand(other) &&
                       !other.mission && walkable && !held;
        }
        rows.push_back(row);
    }
    return rows;
}

auto groupWouldInviteNow(const Bot& bot, const CCharEntity* PChar, const timer::time_point tick, const bool loadFoot) -> bool
{
    if (bot.gateNeed == 0 || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (!questGroupsOn() || !poolErrandBot(bot) || bot.haremBot)
    {
        return false;
    }
    if (questGateStop(bot, PChar, tick, true) != GateStop::None)
    {
        return false;
    }
    auto* online = tickBots();
    if (online == nullptr || bot.withPlayer || PChar->InvitePending.entity.UniqueNo != 0 || charZoning(PChar) || cohortErrand(bot) || !bot.invites.empty())
    {
        return false;
    }
    const int level = static_cast<int>(PChar->GetMLevel());
    const bool partied = !questgroup::partyCountsAsSolo(questTrustsOn(), PChar->PParty != nullptr, partyFormedByTrusts(PChar));
    if (!questgroup::gateHolds(partied, level, static_cast<int>(bot.gateNeed)))
    {
        return false;
    }
    const auto kind = static_cast<questgroup::GateKind>(bot.gateKind);
    questgroup::GateRow self{ bot.charId, bot.gateNation, bot.gateFact, level, true };
    self.fight = questgroup::fightKey(bot.gateKind, bot.gateZone, bot.gateTarget);
    if (kind == questgroup::GateKind::Battlefield)
    {
        self.entry = questgroup::battlefieldEntryLevel(static_cast<uint16>(bot.gateTarget), bot.gateZone);
    }
    const bool stuck = questGroupsFixOn() && (kind == questgroup::GateKind::Battlefield || kind == questgroup::GateKind::Fight);
    const auto rows  = groupSearchRows(bot, PChar, tick, loadFoot);
    if (stuck)
    {
        return !questgroup::pickStuck(self, rows, kind, static_cast<int>(bot.gateNeed), questgroup::kGroupCap).empty();
    }
    return !questgroup::pickGroup(self, rows, kind, static_cast<int>(bot.gateNeed), questgroup::kGroupCap).empty();
}

// True: the gated step is held this check (missionNext set). Runs only for a bot with no trip.
auto questGroupTick(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (bot.gateNeed == 0)
    {
        gateClocks().erase(bot.charId);
        return false;
    }
    if (!questGroupsOn() || !poolErrandBot(bot) || PChar == nullptr)
    {
        clearQuestGate(bot);
        gateClocks().erase(bot.charId);
        return false;
    }
    // An artifact fact is dropped before the throttle. Expiry and a moved step wait for the run, so a throttled tick
    // does not read the mission log.
    if (questGateStop(bot, PChar, tick, false) == GateStop::Artifact)
    {
        clearQuestGate(bot);
        gateClocks().erase(bot.charId);
        return false;
    }
    // S415 R52c (agy R52 #10): at most every kGateTickMs. Between runs the held step's missionNext (set below) holds it.
    auto& clock = gateClocks()[bot.charId];
    if (clock.since != bot.gateSince)
    {
        clock       = GateClock{};
        clock.since = bot.gateSince;
    }
    const bool throttled = clock.nextRun != timer::time_point{} && tick < clock.nextRun;
    // Off: a throttled tick does not hold, so once the 5/10/20 backoff has expired the solo retry starts.
    // On: the gate holds on that tick too, and the unthrottled run is still the one that searches.
    if (!questgroup::gateTickHolds(true, throttled, questGroupsFixOn()))
    {
        return false;
    }
    if (throttled)
    {
        return true;
    }
    clock.nextRun = tick + std::chrono::milliseconds(questgroup::kGateTickMs);
    if (questGateStop(bot, PChar, tick, true) != GateStop::None)
    {
        clearQuestGate(bot); // the step moved on, or the gate is old: the next try re-arms it if still too hard
        gateClocks().erase(bot.charId);
        return false;
    }
    const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(tick - bot.gateSince).count();
    const auto* step = nextFact(PChar, bot.gateNation);
    const int  level = static_cast<int>(PChar->GetMLevel());
    const auto kind  = static_cast<questgroup::GateKind>(bot.gateKind);
    const bool stuckFight = questGroupsFixOn() && (kind == questgroup::GateKind::Battlefield || kind == questgroup::GateKind::Fight);
    const auto selfKey    = questgroup::fightKey(bot.gateKind, bot.gateZone, bot.gateTarget);
    bool       countsSolo = questgroup::partyCountsAsSolo(questTrustsOn(), PChar->PParty != nullptr, partyFormedByTrusts(PChar));
    if (questFightFixOn())
    {
        countsSolo = otherPcs(PChar) == 0; // QUEST_FIGHT_FIX: a party of one PC holds like solo
    }
    bool        fillParty = false;
    std::size_t fillSeats = 0;
    if (PChar->PParty != nullptr && !countsSolo)
    {
        // A recruit row is a camp party forming. recruitFor follows a lead handover; recruitByLeader still names the
        // previous leader until the row is rekeyed, and that used to let this tick turn the camp into a quest group.
        // A stuck fight with no real player does not take this return: the leader has to leave or invite.
        const bool campLeader = PChar->PParty->GetLeader() == PChar && recruitFor(PChar) != nullptr;
        if (campLeader && !stuckFight)
        {
            return false;
        }
        // In a party whose pool errand bots on this same step can take it as a group: the party takes the step now (the
        // party path). Any other party (a camp party levelling, a real player's, a group still forming): the gate stays.
        // S415 R52c (agy R52 #1): mates are counted on the same step (their own next step, gated or not), and the group
        // must pass groupCanTake: one same-nation camp mate, or the first joiner of a 3-bot farm invite, is not enough.
        int mates    = 0;
        int minLevel = level;
        for (auto* member : PChar->PParty->members)
        {
            auto* ch = dynamic_cast<CCharEntity*>(member);
            if (ch == nullptr || ch == PChar || ch->isDead())
            {
                continue;
            }
            const auto* other = missionBot(ch->id);
            if (other == nullptr || !poolErrandBot(*other))
            {
                continue;
            }
            if (stuckFight)
            {
                const auto key = questgroup::fightKey(other->gateKind, other->gateZone, other->gateTarget);
                if (other->gateNeed == 0 || key != selfKey)
                {
                    continue;
                }
            }
            else if (nationId(ch) != bot.gateNation)
            {
                continue;
            }
            else if (const auto* theirs = nextFact(ch, bot.gateNation); theirs == nullptr || factIndex(theirs) != bot.gateFact)
            {
                continue;
            }
            ++mates;
            minLevel = std::min(minLevel, static_cast<int>(ch->GetMLevel()));
        }
        bool realMember = bot.withPlayer;
        if (!realMember && PChar->PParty->m_PAlliance == nullptr)
        {
            for (const auto* member : PChar->PParty->members)
            {
                if (member == nullptr || member->objtype != TYPE_PC)
                {
                    continue;
                }
                if (missionBot(member->id) == nullptr && !isPoolChar(member->id))
                {
                    realMember = true;
                }
            }
        }
        else if (PChar->PParty->m_PAlliance != nullptr)
        {
            realMember = true;
        }
        if (campLeader && realMember)
        {
            return false;
        }
        if (mates > 0 && !bot.withPlayer && questgroup::partyTakes(kind, mates + 1, minLevel, bot.gateNeed))
        {
            ShowInfoFmt("bots: {} quest group: tries {} {} with {} more", bot.name, nationWord(step->nation), step->mission, mates);
            if (questGroupsFixOn() || bot.trustListN > 0)
            {
                markQuestAttempt(bot, step->nation, step->mission, bot.gateFact, bot.trustListN > 0);
            }
            bot.questGroupFact  = bot.gateFact; // read before clearQuestGate wipes it
            bot.questGroupParty = PChar->PParty->GetPartyID();
            bot.questGrouped    = true; // the camp hold must not drop this step, including a pause or a retry
            clearQuestGate(bot);
            gateClocks().erase(bot.charId);
            reopenStep(bot, tick);
            return false;
        }
        if (stuckFight && !realMember)
        {
            int entry = 0;
            if (kind == questgroup::GateKind::Battlefield)
            {
                entry = questgroup::battlefieldEntryLevel(static_cast<uint16>(bot.gateTarget), bot.gateZone);
            }
            const bool fits = questgroup::withinGroupSlack(kind, level, entry, static_cast<int>(bot.gateNeed));
            if (mates == 0)
            {
                // Under the slack this camp is how the bot levels. Leaving every tick pulls that level away.
                if (fits)
                {
                    leaveParty(bot, packets);
                }
                return true;
            }
            // Still short. The solo retry must not start, or the missing bot stays invite-held for 30 minutes.
            if (PChar->PParty->GetLeader() == PChar)
            {
                const auto partySize = PChar->PParty->members.size();
                fillSeats            = 0;
                if (partySize < questgroup::kGroupCap)
                {
                    fillSeats = questgroup::kGroupCap - partySize;
                }
                fillParty = true;
            }
            else
            {
                return true;
            }
        }
        else
        {
            return false;
        }
    }
    if (!fillParty && !questgroup::gateHolds(false, level, bot.gateNeed))
    {
        ShowInfoFmt("bots: {} quest gate open: {} {} (lv {})", bot.name, nationWord(step->nation), step->mission, level);
        clearQuestGate(bot);
        gateClocks().erase(bot.charId);
        reopenStep(bot, tick); // S415 R52c (review 3): a death guard's backoff stays
        return false;
    }
    // UNBLOCK_GRANTS (owner rule, Dec 8): a farm step gated this long with no group gets its missing item, then runs.
    // A party that is still short skips this: clearing the gate here would start the solo retry.
    // S415 R52c (review 5, agy R52 #4): nothing short any more (the items came another way): the gate clears and the step
    // runs. A grant that cannot be made is tried again after kGrantRetryMs; a full inventory is logged once per gate.
    if (!fillParty && kind == questgroup::GateKind::Farm && step->kind == ms::Kind::Farm)
    {
        uint8 missing = 0;
        for (uint8 i = 0; i < step->nItems; ++i)
        {
            missing += step->items[i] != 0 && inventoryCount(PChar, step->items[i]) < step->counts[i] ? 1 : 0;
        }
        if (missing == 0)
        {
            ShowInfoFmt("bots: {} quest gate open: {} {} (items in hand)", bot.name, nationWord(step->nation), step->mission);
            clearQuestGate(bot);
            gateClocks().erase(bot.charId);
            reopenStep(bot, tick);
            return false;
        }
        if (questgroup::farmGrantDue(unblockGrantsOn(), kind, since) && (clock.nextGrant == timer::time_point{} || tick >= clock.nextGrant))
        {
            clock.nextGrant  = tick + std::chrono::milliseconds(questgroup::kGrantRetryMs);
            auto* bag        = PChar->getStorage(xi::Container::Inventory);
            const auto slotsFree = bag != nullptr ? static_cast<int>(bag->GetFreeSlotsCount()) : 0;
            if (slotsFree < static_cast<int>(missing))
            {
                if (!clock.fullSaid)
                {
                    clock.fullSaid = true;
                    ShowInfoFmt("bots: {} grant waits: inventory full ({} free, {} needed) for {} {}", bot.name, slotsFree, missing, nationWord(step->nation),
                                step->mission);
                }
            }
            else
            {
                // Every missing piece in one claim (Bastok 1-3 wants four fetiches): one grant, not one per 2 h gate.
                auto        claim = ItemClaimTransaction::start(PChar);
                bool        ok    = claim != nullptr;
                std::string what;
                for (uint8 i = 0; ok && i < step->nItems; ++i)
                {
                    const uint32 have = inventoryCount(PChar, step->items[i]);
                    const uint32 want = step->counts[i];
                    if (step->items[i] == 0 || have >= want)
                    {
                        continue;
                    }
                    const uint32 qty = want - have;
                    ok             = claim->give(xi::Container::Inventory, step->items[i], qty, Silence::Yes).has_value();
                    what += fmt::format("{}item {} x{}", what.empty() ? "" : ", ", step->items[i], qty);
                }
                if (ok && !what.empty() && claim->commit())
                {
                    ShowInfoFmt("bots: {} granted {} (unblock: {} {} farm too hard solo for 2 h)", bot.name, what, nationWord(step->nation), step->mission);
                    clearQuestGate(bot);
                    gateClocks().erase(bot.charId);
                    reopenStep(bot, tick);
                    return false;
                }
                if (!clock.fullSaid)
                {
                    clock.fullSaid = true;
                    ShowInfoFmt("bots: {} grant failed for {} {} ({}): tries again in {} min", bot.name, nationWord(step->nation), step->mission,
                                what.empty() ? "nothing to give" : what, questgroup::kGrantRetryMs / 60'000);
                }
            }
        }
    }
    bot.missionNext = partyready::extendTo<timer::time_point>(bot.missionNext, tick + checkGap());
    // Group search: at most every kGroupLookMs; only the lowest id of the group invites. Real players first: a bot with
    // a real player's company, or one already partied or invited, is never picked.
    const auto lookedMs = std::chrono::duration_cast<std::chrono::milliseconds>(tick - bot.gateLookAt).count();
    if (bot.gateLookAt != timer::time_point{} && lookedMs < questgroup::kGroupLookMs)
    {
        return true;
    }
    bot.gateLookAt = tick;
    auto* online   = tickBots();
    // S415 R52c (agy R52 #10): an outgoing invite still queued waits too.
    // S415 R52c HAREM_ERRANDS: a Harem bot neither invites nor is invited for a quest group (a party it led would be a
    // Harem party, which is its hunt); it levels first.
    if (online == nullptr || bot.withPlayer || PChar->InvitePending.entity.UniqueNo != 0 || charZoning(PChar) || cohortErrand(bot) || !bot.invites.empty() ||
        bot.haremBot)
    {
        return true;
    }
    std::erase_if(clock.invited, [&](const auto& row) { return tick - row.second >= std::chrono::milliseconds(questgroup::kReinviteMs); });
    const auto rows = groupSearchRows(bot, PChar, tick, true);
    questgroup::GateRow self{ bot.charId, bot.gateNation, bot.gateFact, level, true };
    self.fight = selfKey;
    if (kind == questgroup::GateKind::Battlefield)
    {
        self.entry = questgroup::battlefieldEntryLevel(static_cast<uint16>(bot.gateTarget), bot.gateZone);
    }
    std::vector<uint32> ids;
    if (fillParty)
    {
        ids = questgroup::pickFill(self, rows, kind, bot.gateNeed, fillSeats);
    }
    else if (stuckFight)
    {
        ids = questgroup::pickStuck(self, rows, kind, bot.gateNeed, questgroup::kGroupCap);
    }
    else
    {
        ids = questgroup::pickGroup(self, rows, kind, bot.gateNeed, questgroup::kGroupCap);
    }
    if (ids.empty())
    {
        return true;
    }
    std::string names;
    for (const auto id : ids)
    {
        if (const auto* other = missionBot(id); other != nullptr && std::ranges::find(bot.invites, other->name) == bot.invites.end())
        {
            bot.invites.push_back(other->name);
            clock.invited[id] = tick; // S415 R52c (review 9)
            names += names.empty() ? other->name : ", " + other->name;
        }
    }
    if (names.empty())
    {
        return true;
    }
    noteInvitesChanged();
    ShowInfoFmt("bots: {} quest group: invites {} for {} {} {} (needs lv {})", bot.name, names, nationWord(step->nation), step->mission,
                questgroup::gateWord(kind), static_cast<int>(bot.gateNeed));
    return true;
}

// QUEST_TRUSTS. The server's canCast has no level curve: 3 trusts, 4 with Rhapsody in White, 5 with Crimson.
// A trust spell is cast on the bot. The client releases one by talking to it.

struct TrustStep
{
    uint8  nation{};
    uint8  log{};
    uint16 quest{};
    uint16 spell{};
    uint16 regZone{};
    uint32 regNpc{};
    float  regX{};
    float  regY{};
    float  regZ{};
    uint16 regEvent{};
    uint16 regEvent2{};
    uint16 teaZone{};
    uint32 teaNpc{};
    float  teaX{};
    float  teaY{};
    float  teaZ{};
};

constexpr TrustStep kTrustSteps[] = {
    { 0, 0, 119, 899, 230, 17719985u, 123.754f, 0.f, 92.125f, 3500, 3504, 231, 17723601u, -229.344f, 7.999f, 22.976f },
    { 1, 1, 92, 897, 236, 17744189u, 81.478f, 7.5f, -24.169f, 434, 438, 237, 17748013u, 66.865f, -13.999f, -4.562f },
    { 2, 2, 96, 898, 241, 17764794u, -23.825f, 2.533f, -44.567f, 863, 867, 242, 17768467u, 2.050f, 0.f, 32.400f },
};

// 912 Naja Salaheem, 922 Lehko Habhoka: the login-campaign cipher trusts (TRUST_UNLOCK). Known ones are called too.
constexpr uint16 kTrustSpells[] = { 896, 897, 898, 899, 900, 901, 902, 903, 905, 909, 910, 912, 916, 917, 922, 968 };

auto trustStepFor(const uint8 nation) -> const TrustStep*
{
    for (const auto& step : kTrustSteps)
    {
        if (step.nation == nation)
        {
            return &step;
        }
    }
    return nullptr;
}

auto trustCastingEnabled() -> bool
{
    return settings::get<uint8>("main.ENABLE_TRUST_CASTING") != 0;
}

auto trustQuestsEnabled() -> bool
{
    return settings::get<uint8>("main.ENABLE_TRUST_QUESTS") != 0;
}

void trustStopSeeking(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar == nullptr || !PChar->isSeekingParty())
    {
        return;
    }
    auto  packet      = makePacket<GP_CLI_COMMAND_CONFIG>();
    auto* config      = packet->as<GP_CLI_COMMAND_CONFIG>();
    config->InviteFlg = 1;
    config->SetFlg    = static_cast<uint8_t>(GP_CLI_COMMAND_CONFIG_SETFLG::Off);
    send(bot, packets, *packet);
    bot.seeking         = false;
    bot.seekingApplied  = false;
}

auto trustPartyReal(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (bot.withPlayer || PChar == nullptr)
    {
        return bot.withPlayer;
    }
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    if (PChar->PParty->m_PAlliance != nullptr)
    {
        return true;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member == nullptr || member->objtype != TYPE_PC)
        {
            continue;
        }
        if (missionBot(member->id) == nullptr && !isPoolChar(member->id))
        {
            return true;
        }
    }
    return false;
}

auto trustRoom(const CCharEntity* PChar) -> int
{
    int seats = 1;
    if (PChar->PParty != nullptr)
    {
        seats = 0;
        for (const auto* member : PChar->PParty->members)
        {
            auto* ch = dynamic_cast<const CCharEntity*>(member);
            if (ch != nullptr && ch->PAI != nullptr && !ch->isDead())
            {
                ++seats;
            }
        }
    }
    seats += static_cast<int>(PChar->PTrusts.size());
    return 6 - seats;
}

auto trustAlreadyOut(const CCharEntity* PChar, const uint16 spell) -> bool
{
    for (const auto* trust : PChar->PTrusts)
    {
        if (trust != nullptr && trust->trustID() == spell)
        {
            return true;
        }
    }
    return false;
}

// QUEST_FIGHT_FIX: the trusts this bot could still call now (known, not out, under trustCap and the party room), and
// whether one of them is a healer. Reads the spell list only; casts nothing.
void callableTrusts(CCharEntity* PChar, int& count, bool& healer)
{
    count  = 0;
    healer = false;
    if (PChar == nullptr || !questTrustsOn())
    {
        return;
    }
    const bool white   = charutils::hasKeyItem(PChar, xi::KeyItem::RhapsodyInWhite);
    const bool crimson = charutils::hasKeyItem(PChar, xi::KeyItem::RhapsodyInCrimson);
    const int  cap     = std::min(trustpick::trustCap(white, crimson) - static_cast<int>(PChar->PTrusts.size()), trustRoom(PChar));
    for (const auto spell : kTrustSpells)
    {
        if (count >= cap)
        {
            break;
        }
        if (charutils::hasSpell(PChar, spell) == 0 || trustAlreadyOut(PChar, spell))
        {
            continue;
        }
        ++count;
        healer = healer || trustpick::roleOf(spell) == trustpick::Role::Healer;
    }
}

// QUEST_FIGHT_FIX: one give-up of a mission fight; the third with no change parks it for this bot.
void noteQuestFightGiveUp(Bot& bot, const uint8 nation, const uint16 mission, const questfight::Shape& shape, const int need)
{
    if (const int until = questfight::noteGiveUp(questFightBook(), bot.charId, nation, mission, shape, need); until != 0)
    {
        ShowInfoFmt("bots: {} parks {} {} until level {} or a party (gave up {} times at lv {}, {} PC, {} trusts)", bot.name, nationWord(nation), mission, until,
                    questfight::kParkAfter, shape.level, shape.pcs, shape.trusts);
    }
}

void trustAddBodies(const CCharEntity* PChar, int& size, bool& healer)
{
    if (!questTrustsOn() || PChar == nullptr)
    {
        return;
    }
    for (auto* trust : PChar->PTrusts)
    {
        if (trust == nullptr || trust->PAI == nullptr || trust->isDead())
        {
            continue;
        }
        ++size;
        const auto job = trust->GetMJob();
        if (job == xi::Job::WHM || job == xi::Job::RDM || job == xi::Job::SCH)
        {
            healer = true;
        }
    }
}

auto trustDeny(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const bool inBattlefield, const uint16 bcnmId, const uint16 zone) -> trustpick::Deny
{
    const bool casting = trustCastingEnabled();
    const bool real    = trustPartyReal(bot, PChar);
    const bool alliance = PChar->PParty != nullptr && PChar->PParty->m_PAlliance != nullptr;
    const bool zoneAllows = PChar->loc.zone != nullptr && PChar->loc.zone->CanUseMisc(xi::ZoneMisc::Trust);
    const bool allows = trustpick::battlefieldAllows(bcnmId, zone);
    const bool leader = PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar;
    const bool seeking = PChar->isSeekingParty();
    bool enmity = false;
    if (PChar->PNotorietyContainer != nullptr)
    {
        enmity = PChar->PNotorietyContainer->hasEnmity();
    }
    bool delay = false;
    if (PChar->PParty != nullptr)
    {
        const auto joined = PChar->PParty->GetTimeLastMemberJoined();
        if (joined != timer::time_point{} && tick >= joined && tick - joined < std::chrono::seconds(120))
        {
            delay = true;
        }
    }
    const int room = trustRoom(PChar);
    const auto deny = trustpick::denied(casting, real, alliance, zoneAllows, inBattlefield, allows, leader, seeking, enmity, delay, room);
    // Seeking is the only deny the off-packet clears. Rank the rest again with seeking off,
    // so enmity, the party-join delay, or a full party still blocks the cast.
    if (deny == trustpick::Deny::Seeking)
    {
        trustStopSeeking(bot, packets, PChar);
        return trustpick::denied(casting, real, alliance, zoneAllows, inBattlefield, allows, leader, false, enmity, delay, room);
    }
    return deny;
}

void trustLogCall(Bot& bot, const ms::Fact& fact)
{
    if (bot.trustSaid)
    {
        return;
    }
    std::string names;
    for (uint8 i = 0; i < bot.trustListN && i < 5; ++i)
    {
        const char* name = trustpick::nameOf(bot.trustList[i]);
        if (name == nullptr)
        {
            continue;
        }
        if (!names.empty())
        {
            names += ", ";
        }
        names += name;
    }
    ShowInfoFmt("bots: {} calls trusts {} for {} {}", bot.name, names, nationWord(fact.nation), fact.mission);
    bot.trustSaid = true;
    markQuestAttempt(bot, fact.nation, fact.mission, factIndex(&fact), true);
}

// True while a cast is still owed, or the last one has not had time to appear.
auto trustCastPending(const Bot& bot, const CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (bot.trustListN == 0 || bot.trustFact == 0xFFFF)
    {
        return false;
    }
    if (bot.trustListAt < bot.trustListN)
    {
        return true;
    }
    if (PChar != nullptr && PChar->PTrusts.empty() && bot.trustWait != timer::time_point{} && tick < bot.trustWait)
    {
        return true;
    }
    return false;
}

auto advanceTrustCasts(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    if (!trustCastPending(bot, PChar, tick))
    {
        return false;
    }
    if (bot.trustListAt >= bot.trustListN)
    {
        return true;
    }
    if (bot.trustWait != timer::time_point{} && tick < bot.trustWait)
    {
        return true;
    }
    trustStopSeeking(bot, packets, PChar);
    const auto spell = bot.trustList[bot.trustListAt];
    trustLogCall(bot, fact);
    castSpell(bot, packets, static_cast<xi::Spell>(spell), PChar);
    bot.trustListAt = static_cast<uint8>(bot.trustListAt + 1);
    // The last cast has to spawn before the fight is judged again. Eight seconds is the gap between casts.
    int wait = 8;
    if (bot.trustListAt >= bot.trustListN)
    {
        wait = 20;
    }
    bot.trustWait = tick + std::chrono::seconds(wait);
    return true;
}

constexpr auto kTrustQuestLimit = std::chrono::minutes(30);

auto trustSolo(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || trustPartyReal(bot, PChar))
    {
        return false;
    }
    return questgroup::partyCountsAsSolo(questTrustsOn(), PChar->PParty != nullptr, partyFormedByTrusts(PChar));
}

auto trustQuestCanWalk(CCharEntity* PChar, const TrustStep& step) -> bool
{
    return PChar != nullptr && PChar->GetMLevel() >= 5 && trustQuestsEnabled() &&
           charutils::getQuestStatus(PChar, step.log, static_cast<uint8>(step.quest)) != 2;
}

auto knowsTrustSpell(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    for (const auto spell : kTrustSpells)
    {
        if (charutils::hasSpell(PChar, spell) != 0)
        {
            return true;
        }
    }
    return false;
}

void clearTrustQuest(Bot& bot)
{
    bot.trustQuest      = 0;
    bot.trustTalks      = 0;
    bot.trustRouteFails = 0;
    bot.trustWait       = {};
    bot.trustQuestSince = {};
    bot.trustZoneAt     = {};
    bot.trustZone       = 0;
}

void armTrustQuest(Bot& bot, const timer::time_point tick)
{
    bot.trustQuest      = 1;
    bot.trustTalks      = 0;
    bot.trustRouteFails = 0;
    bot.trustWait       = {};
    bot.trustQuestSince = tick;
    bot.trustZoneAt     = tick;
    bot.trustZone       = 0;
}

// Learning a trust is not a failed fight. stopTrip would climb the 5/10/20 ladder.
void dropForTrustQuest(Bot& bot)
{
    ShowInfoFmt("bots: {} mission stopped: learning a trust", bot.name);
    dropTrip(bot);
}

// Quest status of the two nations that are not this character's. The registrar reads both.
auto trustBlockOf(CCharEntity* PChar) -> trustwalk::Block
{
    if (PChar == nullptr)
    {
        return trustwalk::Block::Registrar;
    }
    const auto* step = trustStepFor(nationId(PChar));
    if (step == nullptr)
    {
        return trustwalk::Block::Registrar;
    }
    int otherA = trustwalk::kQuestAvailable;
    int otherB = trustwalk::kQuestAvailable;
    int seen   = 0;
    for (const auto& row : kTrustSteps)
    {
        if (row.nation == step->nation)
        {
            continue;
        }
        const int status = charutils::getQuestStatus(PChar, row.log, static_cast<uint8>(row.quest));
        if (seen == 0)
        {
            otherA = status;
        }
        else
        {
            otherB = status;
        }
        ++seen;
    }
    const int own = charutils::getQuestStatus(PChar, step->log, static_cast<uint8>(step->quest));
    return trustwalk::trustBlock(static_cast<int>(PChar->GetMLevel()), trustQuestsEnabled(), own, otherA, otherB);
}

// True: the mission is dropped and the walk is armed. False: the server will not offer the quest,
// this same mission was stopped for a trust inside 6 hours, or the registrar is over the hop cap.
// The caller keeps the trip and the quest group.
// noWalk (TRUST_UNLOCK cover walks): set when the walk will not start for a lasting reason; nullptr for a skipped price.
auto startTrustWalk(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, const char** noWalk = nullptr) -> bool
{
    const auto block   = trustBlockOf(PChar);
    const bool stopped = bot.trustStopAt != timer::time_point{};
    const bool same    = stopped && bot.trustStopNation == fact.nation && bot.trustStopMission == fact.mission;
    auto       since   = std::int64_t{ -1 };
    if (same)
    {
        since = std::chrono::duration_cast<std::chrono::seconds>(tick - bot.trustStopAt).count();
    }
    const auto decision = trustwalk::trustStop(block, same, since);
    if (decision == trustwalk::Stop::Prerequisite)
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::blockRc(block)), trustwalk::blockLine(block));
        if (noWalk != nullptr)
        {
            *noWalk = "not offered";
        }
        return false;
    }
    if (decision == trustwalk::Stop::Cooldown)
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Cooldown), "same mission stopped for a trust within 6 hours; trip stopped, quest gate armed");
        if (noWalk != nullptr)
        {
            *noWalk = "cooldown";
        }
        return false;
    }
    const auto* step = trustStepFor(nationId(PChar));
    if (step == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    const auto here  = PChar->getZone();
    const auto goal  = static_cast<xi::ZoneId>(step->regZone);
    auto       priced = std::int64_t{ -1 };
    if (bot.trustPriceAt != timer::time_point{})
    {
        priced = std::chrono::duration_cast<std::chrono::seconds>(tick - bot.trustPriceAt).count();
    }
    const bool near  = trustwalk::nearNation(step->nation, static_cast<uint16>(here));
    bool fill = trustwalk::trustMayFill(priced, near);
    // A login wave refuses many missions on one tick: at most two cold fills per tick, the rest retry on their next refusal.
    static timer::time_point fillTick{};
    static int               fillsThisTick = 0;
    if (fillTick != tick)
    {
        fillTick      = tick;
        fillsThisTick = 0;
    }
    if (fill && fillsThisTick >= 2)
    {
        fill = false;
    }
    const auto price = trustFootPrice(here, goal, fill);
    if (price.filled)
    {
        bot.trustPriceAt = tick;
        ++fillsThisTick;
    }
    const auto act = trustwalk::trustArmFromPrice(price.known, price.over);
    if (act == trustwalk::Arm::TooFar)
    {
        if (trustwalk::trustLogTooFar(bot.trustFarZone, static_cast<uint16>(here)))
        {
            if (price.unreachable)
            {
                ShowInfoFmt("bots: {} trust walk unreachable on foot", bot.name);
            }
            else
            {
                ShowInfoFmt("bots: {} trust walk too far ({} min)", bot.name, price.minutes);
            }
            bot.trustFarZone = static_cast<uint16>(here);
        }
        if (noWalk != nullptr)
        {
            *noWalk = price.unreachable ? "unreachable" : "too far";
        }
        return false;
    }
    if (act != trustwalk::Arm::Walk)
    {
        return false;
    }
    bot.trustFarZone = 0xFFFF;
    armTrustQuest(bot, tick);
    bot.trustStopNation  = fact.nation;
    bot.trustStopMission = fact.mission;
    bot.trustStopAt      = tick;
    noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Armed), "walk armed");
    dropForTrustQuest(bot);
    return true;
}

auto unlockTrustSpell(Bot& bot, CCharEntity* PChar, const TrustStep& step, const char* how, bool cover) -> bool;

// how: TRUST_UNLOCK's name for this end of a cover walk. The switch off reads nothing new.
void failTrustQuest(Bot& bot, const timer::time_point tick, const char* questName, const char* how = "gave up")
{
    // fix64: where it gave up. 41.5.63: four San d'Oria walkers went 15 min with no line in East Ronfaure.
    if (const auto* PChar = bot.entity(); PChar != nullptr && PChar->loc.zone != nullptr)
    {
        ShowInfoFmt("bots: {} trust quest {} gave up in zone {} at {:.1f},{:.1f},{:.1f}", bot.name, questName, static_cast<uint16>(PChar->getZone()), PChar->loc.p.x,
                    PChar->loc.p.y, PChar->loc.p.z);
    }
    else
    {
        ShowInfoFmt("bots: {} trust quest {} gave up", bot.name, questName);
    }
    noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::GaveUp), "gave up");
    clearTrustQuest(bot);
    bot.missionNext = tick + kTrustQuestLimit;
    // TRUST_UNLOCK: only cover walks are armed, and no cover walk ends without the spell.
    if (trustUnlockOn())
    {
        if (auto* PChar = bot.entity(); PChar != nullptr)
        {
            // Learned, not failed: no give-up backoff, as "done".
            if (const auto* step = trustStepFor(nationId(PChar)); step != nullptr && unlockTrustSpell(bot, PChar, *step, how, true))
            {
                bot.missionNext = tick;
            }
        }
    }
}

// The spell is saved. UNBLOCK_GRANTS off: the caller keeps walking the quest.
auto grantTrustSpell(Bot& bot, CCharEntity* PChar, const uint16 spell, const char* questName) -> bool
{
    if (!unblockGrantsOn() || PChar == nullptr)
    {
        return false;
    }
    charutils::addSpell(PChar, spell);
    charutils::SaveSpell(PChar, spell);
    const char* who = trustpick::nameOf(spell);
    if (who == nullptr)
    {
        who = "trust";
    }
    ShowInfoFmt("bots: {} granted trust spell {} (unblock: {} cannot run, review later)", bot.name, who, questName);
    return true;
}

// TRUST_UNLOCK. Key items by nation 0/1/2 (key_item.codegen.lua): the institute card the registrar gives, the permit
// the quest rewards. xi.title.THE_TRUSTWORTHY is 894.
constexpr uint16 kInstituteCard[] = { 2500, 2498, 2496 };
constexpr uint16 kTrustPermit[]   = { 2501, 2499, 2497 };
constexpr uint16 kTrustworthy     = 894;

auto hasTrustPermit(CCharEntity* PChar) -> bool
{
    for (const auto ki : kTrustPermit)
    {
        if (charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(ki)))
        {
            return true;
        }
    }
    return false;
}

// The quest ends the way its last cutscene ends it: Excenmille 895/897 (Northern San d'Oria), Naji 982/984 (Metalworks,
// Quest:complete), Kupipi 437/439 (Heavens Tower). completeQuest moves the bit from current to complete, sends both log
// halves and saves (CLuaBaseEntity::completeQuest, ROE event included); the card is taken, the permit given; the title
// only on the first nation's trust (895/982/437; 897/984/439 give none); the quest var is cleared.
void completeTrustQuest(CCharEntity* PChar, const TrustStep& step)
{
    bool otherDone = false;
    for (const auto& row : kTrustSteps)
    {
        if (row.nation != step.nation && charutils::getQuestStatus(PChar, row.log, static_cast<uint8>(row.quest)) == trustwalk::kQuestCompleted)
        {
            otherDone = true;
        }
    }
    auto&       entry = PChar->m_questLog[step.log];
    const auto  slot  = static_cast<std::size_t>(step.quest / 8);
    const auto  bit   = static_cast<uint8>(1u << (step.quest % 8));
    const bool  done  = (entry.complete[slot] & bit) != 0;
    if (!done)
    {
        const auto log = static_cast<xi::QuestLog>(step.log);
        entry.current[slot] &= static_cast<uint8>(~bit);
        entry.complete[slot] |= bit;
        charutils::SendPartialQuestLog(PChar, log, false);
        charutils::SendPartialQuestLog(PChar, log, true);
        charutils::SaveQuestsList(PChar);
        roeutils::event(ROE_QUEST_COMPLETE, PChar, RoeDatagramList{});
    }
    bool keys = false;
    if (const auto card = static_cast<xi::KeyItem>(kInstituteCard[step.nation]); charutils::hasKeyItem(PChar, card))
    {
        charutils::delKeyItem(PChar, card);
        keys = true;
    }
    if (const auto permit = static_cast<xi::KeyItem>(kTrustPermit[step.nation]); !charutils::hasKeyItem(PChar, permit))
    {
        charutils::addKeyItem(PChar, permit);
        keys = true;
    }
    if (keys)
    {
        charutils::SaveKeyItems(PChar);
    }
    if (!done && !otherDone)
    {
        charutils::setTitle(PChar, static_cast<xi::Title>(kTrustworthy));
    }
    switch (step.nation)
    {
        case 0:
            PChar->setCharVar("SandoriaFirstTrust", 0);
            break;
        case 1:
            charutils::ClearCharVarsWithPrefix(PChar, fmt::format("Quest[{}][{}]", step.log, step.quest));
            break;
        case 2:
            PChar->setCharVar("WindurstFirstTrust", 0);
            break;
        default:
            break;
    }
}

// how nullptr: nothing to unlock (a price not known yet). The spell is learned only when missing, the quest completed,
// one line logged. cover false: "(direct)".
auto unlockTrustSpell(Bot& bot, CCharEntity* PChar, const TrustStep& step, const char* how, const bool cover) -> bool
{
    if (PChar == nullptr || how == nullptr)
    {
        return false;
    }
    if (charutils::hasSpell(PChar, step.spell) == 0)
    {
        charutils::addSpell(PChar, step.spell);
        charutils::SaveSpell(PChar, step.spell);
    }
    completeTrustQuest(PChar, step);
    const char* who = trustpick::nameOf(step.spell);
    if (who == nullptr)
    {
        who = "trust";
    }
    if (cover)
    {
        ShowInfoFmt("bots: {} trust unlocked {} (after cover walk: {})", bot.name, who, how);
    }
    else
    {
        ShowInfoFmt("bots: {} trust unlocked {} (direct)", bot.name, who);
    }
    return true;
}

// True when this tick is the walk. A party with another bot is left alone. think() calls this at the mission rank;
// onMission still calls it after the camp hold, for a tick the mission rank did not take.
auto walkTrustQuest(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (bot.trustQuest == 0 || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    const auto* step = trustStepFor(nationId(PChar));
    if (step == nullptr)
    {
        clearTrustQuest(bot);
        return false;
    }
    const char* questName = trustpick::starterName(step->nation);
    const bool hasSpell = charutils::hasSpell(PChar, step->spell) != 0;
    // Already known, and this walk has not spoken. Logging done here was the trust that was already out.
    if (hasSpell && bot.trustTalks == 0)
    {
        clearTrustQuest(bot);
        return false;
    }
    // A zone-in restarts the still clock. Past 30 min the walk gives up only when it stopped entering zones, and at 60.
    if (const auto here = static_cast<uint16>(PChar->getZone()); here != bot.trustZone)
    {
        bot.trustZone   = here;
        bot.trustZoneAt = tick;
    }
    const auto minutesSince = [&](const timer::time_point at)
    {
        return static_cast<int>(std::chrono::duration_cast<std::chrono::minutes>(tick - at).count());
    };
    const bool expired = bot.trustQuestSince != timer::time_point{} &&
                         trustwalk::questExpired(minutesSince(bot.trustQuestSince), minutesSince(bot.trustZoneAt));
    const bool canWalk = trustQuestCanWalk(PChar, *step);
    if (hasSpell)
    {
        ShowInfoFmt("bots: {} trust quest {} done", bot.name, questName);
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Done), "spell learned");
        bot.missionNext = tick;
        clearTrustQuest(bot);
        if (trustUnlockOn())
        {
            unlockTrustSpell(bot, PChar, *step, "done", true);
        }
        return true;
    }
    // The give-up (questExpired: 30 min and still, or 60) counts time yielded in a camp too. It does not grant the spell.
    if (expired)
    {
        failTrustQuest(bot, tick, questName);
        return true;
    }
    const auto stuck = trustwalk::trustStuck(bot.trustTalks, bot.trustRouteFails);
    if (stuck == trustwalk::Stuck::RouteGiveUp)
    {
        failTrustQuest(bot, tick, questName, "route give-up");
        return true;
    }
    if (stuck == trustwalk::Stuck::Grant)
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Talks), "eight talks did not accept the quest");
        // TRUST_UNLOCK: a cover walk ends here with the spell and the quest completed, not with an UNBLOCK_GRANTS grant.
        if (trustUnlockOn())
        {
            bot.missionNext = tick;
            clearTrustQuest(bot);
            unlockTrustSpell(bot, PChar, *step, "eight talks", true);
            return true;
        }
        if (grantTrustSpell(bot, PChar, step->spell, questName))
        {
            bot.missionNext = tick;
            clearTrustQuest(bot);
            return true;
        }
        failTrustQuest(bot, tick, questName, "eight talks");
        return true;
    }
    if (!canWalk)
    {
        failTrustQuest(bot, tick, questName, "quest not walkable");
        return true;
    }
    // Engaged or already under attack: do not walk. This tick falls through to the fight.
    if (!planArbiterB() && trustwalk::fightYieldsWalk(underAttack(PChar), fighting(PChar)))
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::YieldFight), "yields (fight)");
        return false;
    }
    // Not solo, or still inside a battlefield: yield. Never leave a camp or another bot's party.
    if (!trustSolo(bot, PChar) || PChar->PBattlefield != nullptr)
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Yield), "yields (not solo or in a battlefield)");
        return false;
    }
    if (bot.mission && !bot.mission->job && !bot.mission->subjob && !bot.mission->lb && !bot.mission->af)
    {
        dropTrip(bot);
    }
    const bool teacher = charutils::getQuestStatus(PChar, step->log, static_cast<uint8>(step->quest)) == 1;
    uint16 zone = step->regZone;
    uint32 npc  = step->regNpc;
    float  x    = step->regX;
    float  y    = step->regY;
    float  z    = step->regZ;
    if (teacher)
    {
        zone = step->teaZone;
        npc  = step->teaNpc;
        x    = step->teaX;
        y    = step->teaY;
        z    = step->teaZ;
    }
    const auto goal = spotAt(x, y, z);
    if (PChar->getZone() != static_cast<xi::ZoneId>(zone))
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Routing), "routing to the trust npc");
        const auto move = routeToZone(PChar, static_cast<xi::ZoneId>(zone), tick, "trust", &bot, &packets, goal);
        if (move == RouteMove::Failed && (bot.trustWait == timer::time_point{} || tick >= bot.trustWait))
        {
            bot.trustRouteFails = static_cast<uint8>(bot.trustRouteFails + 1);
            bot.trustWait       = tick + std::chrono::seconds(30);
            ShowInfoFmt("bots: {} route to the trust npc failed {}", bot.name, bot.trustRouteFails);
            if (trustwalk::trustStuck(bot.trustTalks, bot.trustRouteFails) == trustwalk::Stuck::RouteGiveUp)
            {
                failTrustQuest(bot, tick, questName, "route give-up");
            }
        }
        return true;
    }
    if (distance(PChar->loc.p, goal) > 6.0f)
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Walking), "walking to the trust npc");
        walkTo(PChar, goal, 6.0f, tick, "trust", &bot, &packets);
        return true;
    }
    if (PChar->isInEvent() && PChar->currentEvent != nullptr && PChar->currentEvent->targetEntity != nullptr && PChar->currentEvent->targetEntity->id == npc)
    {
        const auto eventId = static_cast<uint16>(PChar->currentEvent->eventId);
        const auto option  = trustwalk::registerOption(eventId, step->regEvent, step->regEvent2);
        if (option == 2)
        {
            noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Register), "registrar cutscene option 2");
        }
        else
        {
            noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Teacher), "teacher cutscene option 0");
        }
        endCutscene(bot, packets, PChar, option);
        return true;
    }
    if (PChar->isInEvent())
    {
        return true;
    }
    if (bot.trustWait != timer::time_point{} && tick < bot.trustWait)
    {
        return true;
    }
    auto* entity = dynamic_cast<CNpcEntity*>(zoneutils::GetEntity(npc, TYPE_NPC));
    if (entity == nullptr || entity->loc.zone == nullptr || entity->getZone() != PChar->getZone() || entity->PAI == nullptr || !entity->PAI->IsSpawned())
    {
        // Not a talk, but not a reason to stand here for the whole 30 minutes either: it counts with the route
        // failures, so three misses give up (no grant).
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Missing), "trust npc not spawned");
        bot.trustRouteFails = static_cast<uint8>(bot.trustRouteFails + 1);
        bot.trustWait       = tick + std::chrono::seconds(30);
        if (trustwalk::trustStuck(bot.trustTalks, bot.trustRouteFails) == trustwalk::Stuck::RouteGiveUp)
        {
            failTrustQuest(bot, tick, questName, "npc missing");
        }
        return true;
    }
    if (bot.trustTalks == 0)
    {
        ShowInfoFmt("bots: {} trust quest {} started", bot.name, questName);
    }
    noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Talking), "talks to the trust npc");
    sendTalk(bot, packets, entity->id, entity->targid);
    bot.trustTalks = static_cast<uint8>(bot.trustTalks + 1);
    bot.trustWait  = tick + std::chrono::seconds(4);
    return true;
}

// True: the trip stays (a cast, or the trust quest). False: this fight is not getting a trust.
// startQuest false: inside a battlefield. No spell there walks back out; the door starts the quest.
auto beginTrustCall(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, const bool inBattlefield, const uint16 bcnmId,
                    const uint16 zone, const bool startQuest) -> bool
{
    // A deny or a quest detour must not look like a committed cast. The success path fills the list below.
    bot.trustListN  = 0;
    bot.trustListAt = 0;
    if (charutils::hasKeyItem(PChar, xi::KeyItem::GladiatorialWritOfSummons))
    {
        bot.trustTried = true;
        return false;
    }
    const auto deny = trustDeny(bot, packets, PChar, tick, inBattlefield, bcnmId, zone);
    if (deny != trustpick::Deny::None)
    {
        // Hate and the party-join delay clear. Stick the rest so this fight does not ask again.
        if (deny != trustpick::Deny::Enmity && deny != trustpick::Deny::PartyDelay)
        {
            bot.trustTried = true;
        }
        return false;
    }
    const auto* step = trustStepFor(fact.nation);
    std::vector<trustpick::Known> known;
    bool hasAny = false;
    for (const auto spell : kTrustSpells)
    {
        if (charutils::hasSpell(PChar, spell) == 0)
        {
            continue;
        }
        hasAny = true;
        if (trustAlreadyOut(PChar, spell))
        {
            continue;
        }
        trustpick::Known row;
        row.spell = spell;
        row.role  = trustpick::roleOf(spell);
        known.push_back(row);
    }
    const bool white   = charutils::hasKeyItem(PChar, xi::KeyItem::RhapsodyInWhite);
    const bool crimson = charutils::hasKeyItem(PChar, xi::KeyItem::RhapsodyInCrimson);
    int cap = trustpick::trustCap(white, crimson) - static_cast<int>(PChar->PTrusts.size());
    if (cap < 0)
    {
        cap = 0;
    }
    auto ids = trustpick::pick(known, cap, trustRoom(PChar));
    if (ids.empty() && !hasAny)
    {
        // Inside a battlefield with nothing to cast: the door starts the quest. Do not stick trustTried.
        if (!startQuest)
        {
            return false;
        }
        if (trustSolo(bot, PChar) && step != nullptr && trustQuestCanWalk(PChar, *step))
        {
            bool unlocked = false;
            if (trustUnlockOn() && !trustwalk::coverWalk(bot.charId))
            {
                unlocked = unlockTrustSpell(bot, PChar, *step, "direct", false);
            }
            else
            {
                const char* noWalk = nullptr;
                if (startTrustWalk(bot, PChar, tick, fact, &noWalk))
                {
                    return true;
                }
                // TRUST_UNLOCK: a cover walk that will not start still ends with the spell.
                unlocked = trustUnlockOn() && unlockTrustSpell(bot, PChar, *step, noWalk, true);
            }
            if (!unlocked)
            {
                // The registrar will not offer it, or this mission was stopped for a trust inside 6 hours.
                // Do not grant, and do not stick trustTried: the caller keeps the trip and arms the quest group.
                return false;
            }
            trustpick::Known row;
            row.spell = step->spell;
            row.role  = trustpick::roleOf(step->spell);
            known.push_back(row);
            ids = trustpick::pick(known, 1, trustRoom(PChar));
        }
        else if (trustSolo(bot, PChar) && step != nullptr && grantTrustSpell(bot, PChar, step->spell, trustpick::starterName(step->nation)))
        {
            trustpick::Known row;
            row.spell = step->spell;
            row.role  = trustpick::roleOf(step->spell);
            known.push_back(row);
            ids = trustpick::pick(known, 1, trustRoom(PChar));
        }
    }
    if (ids.empty())
    {
        bot.trustTried = true;
        return false;
    }
    bot.trustListN = 0;
    for (const auto spell : ids)
    {
        if (bot.trustListN >= 5)
        {
            break;
        }
        bot.trustList[bot.trustListN] = spell;
        bot.trustListN                = static_cast<uint8>(bot.trustListN + 1);
    }
    bot.trustListAt = 0;
    bot.trustFact   = factIndex(&fact);
    bot.trustTried  = true;
    bot.trustSaid   = false;
    bot.trustWait   = {};
    return advanceTrustCasts(bot, packets, PChar, tick, fact);
}

auto walkCircle(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, const std::vector<Peer>& peers) -> bool
{
    auto&       trip   = *bot.mission;
    const auto* circle = circleFor(&fact);
    if (circle == nullptr)
    {
        stopTrip(bot, tick, "no path");
        return true;
    }
    if (PChar->PBattlefield != nullptr)
    {
        return fightCircle(bot, packets, PChar, tick, fact, peers, *circle);
    }
    if (!missionBcnmOn() && !(bot.mission && (bot.mission->job || bot.mission->lb)))
    {
        // The switch does not pull a bot out of a map it already walked into, and it does not talk.
        // A job-unlock battlefield is not that switch. Holy Crest still registers.
        if (fact.kind != ms::Kind::Bcnm || battlefieldMap(static_cast<xi::ZoneId>(fact.zone)))
        {
            return true;
        }
        const auto step = goTo(bot, packets, PChar, tick, fact.zone, spotAt(fact.x, fact.y, fact.z), kStand);
        if (step == Step::Arrived && !trip.farmNoted)
        {
            ShowInfoFmt("bots: {} mission waiting on battlefield", bot.name);
            trip.farmNoted = true;
        }
        return true;
    }
    if (fighting(PChar))
    {
        return false;
    }
    // S415 R2: an unpartied nation-mission bot does not walk into a battlefield below its solo
    // floor (Save the Children: three orc NMs lv 6-8 at once). The step fails like a farm too hard solo: stopTrip
    // and the 5/10/20/40-minute backoff, so the bot levels or joins a party and comes back.
    // QUEST_TRUSTS: a battlefield that allows trusts is entered first. The cast is inside, after arrival.
    const bool runner = trip.job || trip.subjob || trip.lb;
    // QUEST_FIGHT_FIX (QUESTFIGHTS2): a real player in the party (alive or KO'd) enters as before; a bot-only party needs
    // the bot's own level >= floor - 3; solo, the floor. Trusts never lower it, and none is walked, unlocked or granted for
    // it (41.5.86: every win in a party lv 19+, every loss lv 10-13 with trusts, bot parties among them).
    const bool fieldFix = questFightFixOn() && !runner && !trip.af;
    const int  floor    = soloBattlefieldFloor(circle->bcnmId, circle->zone);
    const int  level    = static_cast<int>(PChar->GetMLevel());
    const int  pcs      = otherPcs(PChar);
    const bool realPc   = fieldFix && partyHasRealPlayer(PChar->PParty);
    const int  need     = fieldFix ? questfight::battlefieldEntryNeed(floor, realPc, pcs) : floor;
    const bool refused  = fieldFix ? need > 0 && level < need : soloBattlefieldRefused(trustBodies(PChar), runner, level, floor);
    if (refused)
    {
        bool enterForTrusts = false;
        int  callable       = 0;
        if (fieldFix)
        {
            bool callHealer = false;
            callableTrusts(PChar, callable, callHealer);
            ShowInfoFmt("{}", questfight::battlefieldSkipText(bot.name, nationWord(fact.nation), static_cast<int>(fact.mission), circle->name, level,
                                                              callable, need, pcs > 0));
        }
        else if (questTrustsOn() && !bot.trustTried && !runner && trustpick::battlefieldAllows(circle->bcnmId, circle->zone))
        {
            const auto* step = trustStepFor(nationId(PChar));
            if (knowsTrustSpell(PChar))
            {
                enterForTrusts = true;
            }
            else if (step != nullptr && trustSolo(bot, PChar) && trustQuestCanWalk(PChar, *step))
            {
                if (trustUnlockOn() && !trustwalk::coverWalk(bot.charId))
                {
                    enterForTrusts = unlockTrustSpell(bot, PChar, *step, "direct", false);
                }
                else
                {
                    const char* noWalk = nullptr;
                    if (startTrustWalk(bot, PChar, tick, fact, &noWalk))
                    {
                        return true;
                    }
                    enterForTrusts = trustUnlockOn() && unlockTrustSpell(bot, PChar, *step, noWalk, true);
                }
            }
            else if (step != nullptr && trustSolo(bot, PChar) && grantTrustSpell(bot, PChar, step->spell, trustpick::starterName(step->nation)))
            {
                enterForTrusts = true;
            }
        }
        if (!enterForTrusts)
        {
            if (fieldFix)
            {
                if (bot.questAttempt == 0)
                {
                    ++questFightBook().count.skipped; // never entered: not a started try
                }
                noteQuestFightGiveUp(bot, fact.nation, fact.mission, questfight::Shape{ level, 1 + pcs, callable }, need);
            }
            const auto row = rescueRowSuffix(bot, rescueStepKey(bot), "mission battlefield too hard solo", 0, static_cast<uint8>(shard::FightKind::None));
            static std::map<uint32, uint16> floorSaid;
            if (const auto said = floorSaid.find(bot.charId); said == floorSaid.end() || said->second != circle->bcnmId + 1)
            {
                floorSaid[bot.charId] = static_cast<uint16>(circle->bcnmId + 1);
                ShowInfoFmt("bots: {} mission battlefield too hard solo: {} (lv {} < {}, needs a party{})", bot.name, circle->name, level, need, row);
            }
            // QUEST_FIGHT_FIX: the gate waits for the same level the entry rule and the park use. Off: the floor.
            armQuestGate(bot, PChar, fact, questgroup::GateKind::Battlefield, need, tick, circle->zone, circle->bcnmId); // S415 R52 (3)
            stopTrip(bot, tick, "battlefield too hard solo");
            return true;
        }
    }
    if (lossesFull(bot, circle->bcnmId, tick))
    {
        if (bot.mission && bot.mission->lb && bot.lbStop.empty())
        {
            bot.lbStop = "losses";
        }
        bot.missionNext = bot.bcnmLossAt + kLossWindow;
        dropTrip(bot);
        return true;
    }
    const auto step = approachCircle(bot, packets, PChar, tick, *circle);
    if (step != Step::Arrived)
    {
        return true;
    }
    // Outside again after a win or a loss. The next entry has to send 0x05C and log its own result.
    trip.registered = false;
    trip.bcnmLogged = false;
    // Battlefield checks run only while standing at the entrance.
    if (partySynced(PChar) || realInside(PChar) || chooseArea(PChar, *circle) == 0)
    {
        if (trip.playerAt == timer::time_point{})
        {
            trip.playerAt = tick;
        }
        else if (tick - trip.playerAt >= kPlayerWait)
        {
            backoff(bot, tick);
        }
        return true;
    }
    trip.playerAt = {};
    if (stillOutside(peers, PChar, *circle))
    {
        // actedAt is the entrance clock. goTo clears it only when it starts a zone change.
        if (trip.actedAt == timer::time_point{})
        {
            trip.actedAt = tick;
        }
        if (tick - trip.actedAt < kEntryGrace)
        {
            return true;
        }
    }
    if (clearedHere(peers, PChar, *circle) < circle->minPlayers)
    {
        return true;
    }
    if (!resolveNpc(trip, PChar, circle->entry))
    {
        stopTrip(bot, tick, "NPC not found");
        return true;
    }
    ms::Fact menu = fact;
    menu.kind     = ms::Kind::Bcnm;
    menu.csid     = ms::kEntryEvent;
    menu.option   = 0;
    // Shattering Stars opens the menu on a testimony trade. A talk does not list that fight.
    return talkAt(bot, packets, PChar, tick, trip.at, trip.npcId, trip.targid, menu, menu.nItems > 0);
}

// A member who may enter walks the same zoneline, then followIn. Anyone else stays outside it.
auto shadowCircle(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const Circle& circle) -> bool
{
    if (!mayEnter(PChar, circle) || levelBlocked(PChar, circle))
    {
        auto*      lead        = leaderChar(PChar);
        const bool leaderThere = lead != nullptr && static_cast<uint16>(lead->getZone()) == circle.zone;
        if (static_cast<uint16>(PChar->getZone()) == circle.zone || leaderThere)
        {
            if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
            {
                PChar->PAI->PathFind->Clear();
            }
            return true;
        }
        return false;
    }
    if (static_cast<uint16>(PChar->getZone()) != circle.zone)
    {
        if (bot.mission)
        {
            approachCircle(bot, packets, PChar, tick, circle);
        }
        return true;
    }
    armCircleDoor(bot, PChar);
    return false;
}

// SAND1_FARM_FIX: per bot, the item whose farm stopped on the no-source cap, and the 6-hour park after the second stop.
auto farmParkBook() -> farmunplaced::ParkBook&
{
    static farmunplaced::ParkBook book;
    return book;
}

// SAND1_FARM_FIX: a nation mission's park holds the nation walk too; other trips keep their own backoff ladder.
void holdFarmPark(Bot& bot, const timer::time_point until)
{
    const auto& trip = *bot.mission;
    if (!trip.af && !trip.subjob && !trip.job && !trip.lb && bot.missionNext < until)
    {
        bot.missionNext = until;
    }
}

auto walkFarm(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, CCharEntity* needy) -> bool
{
    auto& trip = *bot.mission;
    const auto item = missingItem(needy != nullptr ? needy : PChar, fact);
    if (item == 0)
    {
        return true;
    }
    if (sand1FarmFixOn() && farmunplaced::parked(farmParkBook(), bot.charId, item, tick))
    {
        const auto until = farmParkBook().bots[bot.charId].until;
        holdFarmPark(bot, until); // before stopTrip, which drops the trip
        stopTrip(bot, tick, "farm parked: no source");
        return true;
    }
    if (shortOf(PChar, item))
    {
        bot.farmItem = item;
        bot.farmGoal = 1;
        for (uint8 i = 0; i < fact.nItems; ++i)
        {
            if (fact.items[i] == item)
            {
                bot.farmGoal = fact.counts[i];
            }
        }
    }
    else
    {
        bot.farmItem = 0;
        bot.farmGoal = 0;
    }
    if (fighting(PChar))
    {
        return false;
    }
    if (bot.focusTarget != 0)
    {
        return false;
    }
    // S4142R: an unpartied nation-mission bot farms only Even Match or easier droppers.
    // A party, or a job/subjob/limit-break runner: no cap, and nothing below reads it.
    const bool capped = missionFarmCapped(PChar->PParty != nullptr, trip.job || trip.subjob || trip.lb);
    // The spawn list is walked at most once per MISSION_CHECK_SECONDS, or when that mob is gone.
    // The walk to the saved spot still happens every tick. Only the lookup is gated.
    const bool cached = trip.mobId != 0 && trip.farmScan != timer::time_point{};
    const bool mobUp  = cached && livingMob(PChar, trip.mobId) != nullptr;
    const bool reuse  = mobUp || (cached && tick < trip.farmScan + checkGap());
    std::optional<MissionFarmSpot> spot;
    if (reuse)
    {
        spot = MissionFarmSpot{ trip.zone, trip.at, trip.mobId };
    }
    else
    {
        trip.farmScan = tick;
        MissionFarmLook look;
        look.capped = capped;
        spot        = missionFarmSpot(PChar, item, capped ? &look : nullptr);
        const auto pick = missionFarmPick(spot.has_value(), !look.tooHard.empty());
        if (pick == MissionFarmPick::TooHardSolo)
        {
            // Every loaded dropper is Tough or worse for this unpartied bot. Not a wait forever: the step
            // fails, backs off 5/10/20/40 minutes, and the bot levels or joins a party meanwhile.
            uint32 blocker = 0;
            if (look.hardId != 0)
            {
                blocker = look.hardId;
            }
            else if (spot)
            {
                blocker = spot->mobId;
            }
            const auto row = rescueRowSuffix(bot, rescueStepKey(bot), "mission farm too hard solo", blocker,
                                             static_cast<uint8>(shard::FightKind::MissionFarm));
            static std::map<uint32, std::string> hardSaid;
            if (missionFarmHardSayDue(hardSaid[bot.charId], look.tooHard))
            {
                ShowInfoFmt("bots: {} mission farm too hard solo: {}{}", bot.name, look.tooHard, row);
            }
            trip.mobId = 0;
            armQuestGate(bot, PChar, fact, questgroup::GateKind::Farm, look.hardLevel, tick, fact.zone, 0); // S415 R52 (3)
            stopTrip(bot, tick, "farm too hard solo");
            return true;
        }
        if (!spot)
        {
            trip.mobId = 0;
            if (!trip.farmNoted)
            {
                ShowInfoFmt("bots: {} mission waiting on farm {}", bot.name, item);
                trip.farmNoted = true;
            }
            // SAND1_FARM_FIX: a wait with no source is capped; the trip stops and the mission backoff retries it later.
            if (sand1FarmFixOn())
            {
                if (trip.farmWaitSince == timer::time_point{})
                {
                    trip.farmWaitSince = tick;
                    // SAND1B: the walk toward the window that just closed would keep its trip clock through the wait
                    // and fail the hop cap on the next window's first tick. End it; the next window plans afresh.
                    if (farmunplaced::waitEndsWalk(true, true, routeNamed(bot.charId, trip.subjob ? "subjob" : "mission")))
                    {
                        endRoute(bot.charId, arbiter::PlanKind::Mission);
                    }
                }
                else if (farmunplaced::waitCapped(trip.farmWaitSince, tick))
                {
                    const char* why   = farmunplaced::stopWhy(farmSourceKnown(item));
                    const auto  until = farmunplaced::noteStop(farmParkBook(), bot.charId, item, tick);
                    ShowInfoFmt("bots: {} mission farm source missing: item {}, {} (waited {} min{})", bot.name, item, why,
                                std::chrono::duration_cast<std::chrono::minutes>(farmunplaced::kWaitCap).count(),
                                until != timer::time_point{} ? ", parked 6 h" : "");
                    if (until != timer::time_point{})
                    {
                        holdFarmPark(bot, until); // before stopTrip, which drops the trip
                    }
                    stopTrip(bot, tick, "farm source missing");
                }
            }
            return true;
        }
        trip.farmWaitSince = {};
        trip.zone  = spot->zone;
        trip.at    = spot->pos;
        trip.mobId = spot->mobId;
    }
    trip.farmNoted = false;
    const auto step = goTo(bot, packets, PChar, tick, static_cast<uint16>(spot->zone), spot->pos, 20.0f);
    if (step != Step::Arrived)
    {
        return true;
    }
    if (auto* mob = livingMob(PChar, spot->mobId); mob != nullptr)
    {
        // Capped: the spawn may have come up at a higher level than the lookup saw, or the spot was found
        // while partied. Look again next tick instead of handing dropToughPick a Tough focus every tick.
        if (!missionFarmMobOk(PChar, mob, capped))
        {
            trip.mobId    = 0;
            trip.farmScan = {};
            return true;
        }
        bot.focusTarget = mob->id;
        trip.mobId      = mob->id;
        return true;
    }
    return true;
}

auto inParty(CCharEntity* PChar, const uint32 id) -> bool
{
    if (id == 0)
    {
        return false;
    }
    if (id == PChar->id)
    {
        return true;
    }
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member != nullptr && member->id == id)
        {
            return true;
        }
    }
    return false;
}

// A real player owns the NM, or is the one it is swinging at. The party's own claim is still this fight.
auto outsiderOn(CCharEntity* PChar, CBattleEntity* mob) -> bool
{
    auto* row = dynamic_cast<CMobEntity*>(mob);
    if (row == nullptr)
    {
        return false;
    }
    const auto owner = row->m_OwnerID.isSet() ? row->m_OwnerID.UniqueNo : 0;
    if (owner != 0 && !inParty(PChar, owner))
    {
        return true;
    }
    if (const auto* target = row->GetBattleTarget(); target != nullptr && target->objtype == TYPE_PC && !inParty(PChar, target->id))
    {
        return true;
    }
    return false;
}

// limitBreakLabel: walkNm names a limit break. clearNoted: walkSlay forgets the wait line once the mob is up.
// waitingOn, when set, is the line printed while that mob is not spawned.
auto walkHunt(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact,
              CBattleEntity* (*findMob)(CCharEntity*, const ms::Fact&), const bool limitBreakLabel, const bool clearNoted, const char* waitingOn) -> bool
{
    auto&      trip = *bot.mission;
    const auto camp = spotAt(fact.x, fact.y, fact.z);
    const auto zone = static_cast<xi::ZoneId>(fact.zone);
    if (PChar->getZone() != zone)
    {
        if (fighting(PChar))
        {
            return false;
        }
        goTo(bot, packets, PChar, tick, fact.zone, camp, 20.0f);
        return true;
    }
    auto*      mob    = findMob(PChar, fact);
    const bool player = realPlayerAt(zone, camp, kPlayerGap) != nullptr || (mob != nullptr && realPlayerAt(zone, mob->loc.p, kPlayerGap) != nullptr);
    if (player || (mob != nullptr && outsiderOn(PChar, mob)))
    {
        dropFocus(bot);
        if (!trip.farmNoted)
        {
            const char* what = "mission";
            if (limitBreakLabel && trip.lb)
            {
                what = "limit break";
            }
            else if (trip.job)
            {
                what = "job quest";
            }
            ShowInfoFmt("bots: {} {} yields camp", bot.name, what);
            trip.farmNoted = true;
        }
        auto away = camp;
        away.x += 20.0f;
        goTo(bot, packets, PChar, tick, fact.zone, away, kStand);
        return true;
    }
    if (fighting(PChar) || bot.focusTarget != 0)
    {
        return false;
    }
    const auto step = goTo(bot, packets, PChar, tick, fact.zone, camp, 20.0f);
    if (step != Step::Arrived)
    {
        return true;
    }
    // An artifact group fight waits until enough of the party is near. onArtifact sets afGather
    // while members are still crossing this zone; walkHunt would otherwise count them as here.
    if (trip.af && trip.afGather)
    {
        return true;
    }
    if (mob != nullptr)
    {
        // S415 R10: an unpartied nation-mission bot does not take an Incredibly Tough mission fight
        // (Warchief Vatgit lv16 on L10-12 bots). The step stops like a battlefield below its solo floor: stopTrip and
        // the 5/10/20/40-minute backoff, so the bot levels or joins a party and comes back.
        // S415 R52 (owner rule, Dec 8): an NM step (Kind::Nm) is judged by the NM's level and the party, never by con
        // (any NM checks Incredibly Tough, even for a party of the right level). A slay count (ordinary mobs) keeps con.
        const bool runner  = trip.job || trip.subjob || trip.lb;
        const bool ordered = orderedThisMob(bot.orderedFocus, mob->id);
        if (questTrustsOn() && advanceTrustCasts(bot, packets, PChar, tick, fact))
        {
            return true;
        }
        if (fact.kind == ms::Kind::Nm)
        {
            int  size     = 1;
            int  minLevel = static_cast<int>(PChar->GetMLevel());
            bool healer   = false;
            const auto healerJob = [](const CCharEntity* ch)
            {
                const auto job = ch->GetMJob();
                return job == xi::Job::WHM || job == xi::Job::RDM || job == xi::Job::SCH;
            };
            healer = healerJob(PChar);
            // S415 R52c (review 2, agy R52 #6): members still zoning or in another zone are on their way (pfollow): the
            // whole living party is judged, and the fight waits up to kBossGatherMs for them before it is judged on the
            // members in the zone only.
            int  awaySize     = 0;
            int  awayMin      = minLevel;
            bool awayHealer   = false;
            if (PChar->PParty != nullptr)
            {
                for (auto* member : PChar->PParty->members)
                {
                    auto* ch = dynamic_cast<CCharEntity*>(member);
                    if (ch == nullptr || ch == PChar || ch->isDead())
                    {
                        continue;
                    }
                    if (ch->loc.zone == nullptr || ch->getZone() != PChar->getZone() || charZoning(ch))
                    {
                        ++awaySize;
                        awayMin    = std::min(awayMin, static_cast<int>(ch->GetMLevel()));
                        awayHealer = awayHealer || healerJob(ch);
                        continue;
                    }
                    ++size;
                    minLevel = std::min(minLevel, static_cast<int>(ch->GetMLevel()));
                    healer   = healer || healerJob(ch);
                }
            }
            const int pcsHere = size;
            trustAddBodies(PChar, size, healer);
            const int intended = static_cast<int>(mob->GetMLevel());
            static std::map<uint32, timer::time_point> bossWait;
            if (awaySize > 0 && !questgroup::bossFightRefused(runner, ordered, size + awaySize, healer || awayHealer,
                                                               std::min(minLevel, awayMin), intended))
            {
                auto& since = bossWait[bot.charId];
                if (since == timer::time_point{})
                {
                    since = tick;
                }
                if (tick - since < std::chrono::milliseconds(questgroup::kBossGatherMs))
                {
                    return true; // the party can take it once it is here
                }
            }
            else
            {
                bossWait.erase(bot.charId);
            }
            if (questgroup::bossFightRefused(runner, ordered, size, healer, minLevel, intended))
            {
                bossWait.erase(bot.charId);
                // QUEST_FIGHT_FIX: judge the fight with every trust the bot could still call before calling any. A fight
                // that loses even then is skipped with a named reason, not cast for and given up 20 s later.
                const bool fightFix   = questFightFixOn() && !runner && !ordered && !trip.af;
                int        callable   = 0;
                bool       callHealer = false;
                if (fightFix)
                {
                    callableTrusts(PChar, callable, callHealer);
                }
                const int  trustsOut = size - pcsHere;
                const int  need      = questfight::trustNeed(intended, pcsHere, trustsOut + callable, healer || callHealer);
                if (fightFix && questTrustsOn() && !bot.trustTried && callable > 0 &&
                    questgroup::bossFightRefused(false, false, size + callable, healer || callHealer, minLevel, intended))
                {
                    bot.trustTried = true;
                    ShowInfoFmt("bots: {} skips {} {} fight: {} lv {} too hard with {} trusts (lv {}, needs lv {})", bot.name, nationWord(fact.nation), fact.mission,
                                prettyName(mob->getName()), intended, trustsOut + callable, minLevel, need);
                }
                if (questTrustsOn() && !runner && !bot.trustTried &&
                    beginTrustCall(bot, packets, PChar, tick, fact, PChar->PBattlefield != nullptr, battlefieldIdOf(PChar), static_cast<uint16>(PChar->getZone()), true))
                {
                    return true;
                }
                const auto row = rescueRowSuffix(bot, rescueStepKey(bot), size > 1 ? "mission fight too hard for the party" : "mission fight too hard solo",
                                                 mob->id, static_cast<uint8>(shard::FightKind::Boss));
                static std::map<uint32, uint32> bossSaid;
                // QUEST_FIGHT_FIX: every give-up names the mob (the dedup below was per process, so later ones named nothing).
                if (const auto said = bossSaid.find(bot.charId); fightFix || said == bossSaid.end() || said->second != mob->id)
                {
                    bossSaid[bot.charId] = mob->id;
                    ShowInfoFmt("bots: {} mission fight too hard {}: {} (lv {}; {} in zone, lowest lv {}{}{})", bot.name, size > 1 ? "for the party" : "solo",
                                prettyName(mob->getName()), intended, size, minLevel, healer ? ", healer" : "", row);
                }
                uint32 fightTarget = fact.npc;
                if (fightTarget == 0)
                {
                    fightTarget = factIndex(&fact);
                }
                // QUEST_FIGHT_FIX: the gate waits for the level the bot's trusts make enough, not the solo lv + 2.
                armQuestGate(bot, PChar, fact, questgroup::GateKind::Fight, fightFix ? need : intended - questgroup::bossSlack(1, false), tick, fact.zone,
                             fightTarget); // solo need: lv + 2
                bool partied = !questgroup::partyCountsAsSolo(questTrustsOn(), PChar->PParty != nullptr, partyFormedByTrusts(PChar));
                if (fightFix)
                {
                    partied = otherPcs(PChar) > 0; // a party of one PC (trusts or a leftover) is solo
                    if (bot.questAttempt == 0)
                    {
                        ++questFightBook().count.skipped; // no try started: stopTrip counts a try that called trusts as gave up
                    }
                    noteQuestFightGiveUp(bot, fact.nation, fact.mission, questfight::Shape{ minLevel, 1 + otherPcs(PChar), trustsOut + callable }, need);
                }
                const bool afTrip  = trip.af; // Grok AF1: read before stopTrip drops the trip
                const auto afFact  = trip.fact;
                // Grok AF2: an artifact group fight uses the same gate as a nation fight. armQuestGate skips af trips.
                if (afTrip && !partied)
                {
                    noteAfFightGate(bot, PChar, afFact, intended, tick);
                }
                stopTrip(bot, tick, size > 1 ? "fight too hard for the party" : "fight too hard solo");
                if (partied)
                {
                    // S415 R52c (review 2): a party gets no gate (armQuestGate is for a solo bot); its levels do not move in
                    // 5-40 min, so the step waits kPartyBossWaitMs (never shortening a longer wait).
                    // Grok AF1: an artifact step waits on afNext, so the nation walk is not held.
                    auto& slot = afTrip ? bot.afNext : bot.missionNext;
                    slot       = partyready::extendTo(slot, tick + std::chrono::milliseconds(questgroup::kPartyBossWaitMs));
                    if (afTrip)
                    {
                        bot.afLadder = false; // an hour, not the 40-minute ladder a gate may release
                    }
                }
                return true;
            }
            bossWait.erase(bot.charId);
        }
        else if (missionFightRefused(trustBodies(PChar), runner, ordered,
                                     static_cast<uint8>(charutils::CheckMob(PChar->GetMLevel(), mob))))
        {
            if (questTrustsOn() && !runner && !bot.trustTried &&
                beginTrustCall(bot, packets, PChar, tick, fact, PChar->PBattlefield != nullptr, battlefieldIdOf(PChar), static_cast<uint16>(PChar->getZone()), true))
            {
                return true;
            }
            const auto row = rescueRowSuffix(bot, rescueStepKey(bot), "mission fight too hard solo", mob->id, static_cast<uint8>(shard::FightKind::Mission));
            static std::map<uint32, uint32> hardSaid;
            if (const auto said = hardSaid.find(bot.charId); said == hardSaid.end() || said->second != mob->id)
            {
                hardSaid[bot.charId] = mob->id;
                ShowInfoFmt("bots: {} mission fight too hard solo: {} (lv {}, Incredibly Tough, needs a party{})", bot.name, prettyName(mob->getName()),
                            static_cast<int>(mob->GetMLevel()), row);
            }
            uint32 fightTarget = fact.npc;
            if (fightTarget == 0)
            {
                // The same step, not whichever mob was nearest. A live id is different for every bot.
                fightTarget = factIndex(&fact);
            }
            armQuestGate(bot, PChar, fact, questgroup::GateKind::Fight, static_cast<int>(mob->GetMLevel()), tick, fact.zone, fightTarget); // S415 R52 (3)
            stopTrip(bot, tick, "fight too hard solo");
            return true;
        }
        if (clearNoted)
        {
            trip.farmNoted = false;
        }
        bot.focusTarget = mob->id;
        trip.mobId      = mob->id;
        return false;
    }
    if (waitingOn != nullptr && !trip.farmNoted)
    {
        ShowInfoFmt("bots: {} {}", bot.name, waitingOn);
        trip.farmNoted = true;
    }
    return true;
}

auto walkNm(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    return walkHunt(
        bot, packets, PChar, tick, fact,
        [](CCharEntity* who, const ms::Fact& row) -> CBattleEntity* {
            if (auto* mob = livingMob(who, row.npc))
            {
                return mob;
            }
            // Grok AF2: The Doorman pops Gavotvut and Barakbok together. The row names one; the other is still this fight.
            if (const auto ally = afAlly(row.npc); ally != 0)
            {
                return livingMob(who, ally);
            }
            return nullptr;
        },
        true, false, nullptr);
}

// Bastok 3-1 counts Copper Quadav deaths. The name on the entity is the script name with underscores.
auto copperQuadav(CCharEntity* PChar) -> CMobEntity*
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return nullptr;
    }
    CMobEntity* best     = nullptr;
    auto        bestDist = 0.0f;
    snapshotMobs(PChar->loc.zone, [&](CMobEntity* mob) {
        if (mob == nullptr || mob->isDead() || mob->PAI == nullptr || !mob->PAI->IsSpawned())
        {
            return;
        }
        auto name = mob->name;
        for (auto& ch : name)
        {
            if (ch == '_')
            {
                ch = ' ';
            }
        }
        if (name != "Copper Quadav")
        {
            return;
        }
        const auto dist = distance(PChar->loc.p, mob->loc.p);
        if (best == nullptr || dist < bestDist)
        {
            best     = mob;
            bestDist = dist;
        }
    });
    return best;
}

auto walkSlay(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    return walkHunt(
        bot, packets, PChar, tick, fact,
        [](CCharEntity* who, const ms::Fact&) -> CBattleEntity* { return copperQuadav(who); },
        false, true, "mission waiting on copper quadav");
}

auto walkRock(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    const auto which = charVar(PChar, fact);
    if (which < 0 || which >= static_cast<int32>(std::size(ms::kFossilRocks)))
    {
        return true;
    }
    const auto& row = ms::kFossilRocks[static_cast<std::size_t>(which)];
    ms::Fact    as  = fact;
    as.quiet        = 1;
    as.csid         = 0;
    return walkNpc(bot, packets, PChar, tick, as, static_cast<uint16>(row.zone), spotAt(row.x, row.y, row.z), row.npc, false);
}

auto walkCrystal(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    const auto id = heldCrystal(PChar);
    if (id == 0)
    {
        return true;
    }
    ms::Fact as = fact;
    as.quiet    = 1;
    as.csid     = 0;
    as.nItems   = 1;
    as.items[0] = id;
    as.counts[0] = 1;
    return walkNpc(bot, packets, PChar, tick, as, fact.zone, spotAt(fact.x, fact.y, fact.z), fact.npc, true);
}

auto gilCount(CCharEntity* PChar) -> uint32
{
    return gilOf(PChar);
}

auto walkShop(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    auto& trip = *bot.mission;
    const auto at = spotAt(fact.x, fact.y, fact.z);
    const auto step = goTo(bot, packets, PChar, tick, fact.zone, at, kStand);
    if (step != Step::Arrived)
    {
        return true;
    }
    if (!resolveNpc(trip, PChar, fact.npc))
    {
        stopTrip(bot, tick, "NPC not found");
        return true;
    }
    if (realPlayerNear(PChar, trip.at) || otherBotNear(PChar, trip.at))
    {
        if (trip.playerAt == timer::time_point{})
        {
            trip.playerAt = tick;
        }
        else if (tick - trip.playerAt >= kPlayerWait)
        {
            backoff(bot, tick);
        }
        return true;
    }
    trip.playerAt = {};
    if (!trip.acted)
    {
        sendTalk(bot, packets, trip.npcId, trip.targid);
        trip.acted   = true;
        trip.actedAt = tick;
    }
    auto* box = PChar->Container;
    if (box == nullptr || box->getExSize() == 0)
    {
        if (tick - trip.actedAt > kEventWait)
        {
            trip.acted = false;
        }
        return true;
    }
    int slot = -1;
    for (uint8 i = 0; i < box->getExSize(); ++i)
    {
        if (box->getItemID(i) == ms::kItemPick)
        {
            slot = static_cast<int>(i);
            break;
        }
    }
    if (slot < 0)
    {
        ShowInfoFmt("bots: {} mission blocked: {} has no player source", bot.name, ms::kItemPick);
        stopTrip(bot, tick, "no player source");
        return true;
    }
    if (trip.registered)
    {
        return true;
    }
    const auto price = box->getQuantity(static_cast<uint8>(slot));
    const auto gil   = gilCount(PChar);
    auto*      bag   = PChar->getStorage(xi::Container::Inventory);
    const auto room  = bag != nullptr ? bag->GetFreeSlotsCount() : 0;
    if (price == 0 || gil < price)
    {
        stopTrip(bot, tick, "short on gil");
        return true;
    }
    if (room == 0)
    {
        stopTrip(bot, tick, "inventory full");
        return true;
    }
    auto qty = std::min<uint32>(3, gil / price);
    qty      = std::min<uint32>(qty, room);
    auto  packet = makePacket<GP_CLI_COMMAND_SHOP_BUY>();
    auto* buy    = packet->as<GP_CLI_COMMAND_SHOP_BUY>();
    buy->ItemNum           = qty;
    buy->ShopItemIndex     = static_cast<uint16>(slot);
    buy->PropertyItemIndex = 0;
    send(bot, packets, *packet);
    trip.registered = true;
    return true;
}

auto runFact(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, const std::vector<Peer>& peers) -> bool
{
    auto& trip = *bot.mission;
    if (trip.act != MissionAct::Walk && !fightStep(fact.kind))
    {
        trip.seenInit = false;
    }
    const bool circleOn = fact.kind == ms::Kind::Bcnm ||
                          (fact.kind == ms::Kind::Wait && circleFor(&fact) != nullptr && (missionBcnmOn() || PChar->PBattlefield != nullptr));
    // A Kind::Farm leg kills ordinary drop mobs; an NM or a slay is the mission's own target (dropToughPick).
    trip.farmLeg = fact.kind == ms::Kind::Farm;
    if (fact.kind == ms::Kind::Farm || fact.kind == ms::Kind::Nm || fact.kind == ms::Kind::Slay)
    {
        trip.act = MissionAct::Farm;
    }
    else if (circleOn)
    {
        trip.act = MissionAct::Bcnm;
    }
    else
    {
        if (trip.act == MissionAct::Farm || trip.act == MissionAct::Bcnm)
        {
            dropFocus(bot);
        }
        trip.act = MissionAct::Walk;
    }
    retarget(trip, fact);
    if (poolErrandBot(bot) && !trip.job && !trip.subjob && !trip.lb && fact.mission != 255 &&
        (bot.poolMissionNation != fact.nation || bot.poolMission != fact.mission))
    {
        bot.poolMissionNation = fact.nation;
        bot.poolMission       = fact.mission;
        ShowInfoFmt("bots: {} (pool) starts mission {} {}", bot.name, nationWord(fact.nation), fact.mission);
    }
    noteMission(bot, PChar);

    // The switch is off: hold the trip so rank farming does not start, and do not path in.
    if (fact.kind == ms::Kind::Wait && !circleOn)
    {
        if (!trip.farmNoted)
        {
            ShowInfoFmt("bots: {} mission waiting on battlefield", bot.name);
            trip.farmNoted = true;
        }
        return false;
    }
    if (fact.fork != 0 && !trip.farmNoted)
    {
        const auto item = fact.nItems > 0 ? fact.items[0] : 0;
        ShowInfoFmt("bots: {} mission leg {}", bot.name, item);
        trip.farmNoted = true;
    }
    if (fact.fork == 0 && fact.nItems > 0 && holding(PChar, fact) && !trip.farmNoted &&
        (fact.kind == ms::Kind::Npc || fact.kind == ms::Kind::GuardTrade))
    {
        ShowInfoFmt("bots: {} mission has {}", bot.name, fact.items[0]);
        trip.farmNoted = true;
    }

    if (bot.bazaar || bot.auction)
    {
        return false;
    }
    if (bot.bcnmRestUntil != timer::time_point{} && tick < bot.bcnmRestUntil && PChar->PBattlefield == nullptr && !zoning(PChar))
    {
        if (PChar->StatusEffectContainer == nullptr || !PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
        {
            auto packet = makePacket<GP_CLI_COMMAND_CAMP>();
            packet->as<GP_CLI_COMMAND_CAMP>()->Mode = static_cast<uint32_t>(GP_CLI_COMMAND_CAMP_MODE::On);
            send(bot, packets, *packet);
        }
        return true;
    }
    if (!zoning(PChar))
    {
        standUp(bot, packets, PChar);
        if (bot.sitting || (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing)))
        {
            return true;
        }
    }
    dropSide(bot, packets, tick);

    if (fact.kind == ms::Kind::Nm)
    {
        return walkNm(bot, packets, PChar, tick, fact);
    }
    if (fact.kind == ms::Kind::Slay)
    {
        return walkSlay(bot, packets, PChar, tick, fact);
    }
    if (fact.kind == ms::Kind::Farm)
    {
        CCharEntity* needy = PChar;
        for (const auto& peer : peers)
        {
            if (peer.fact != nullptr && factIndex(peer.fact) == factIndex(&fact) && missingItem(peer.ch, fact) != 0)
            {
                needy = peer.ch;
                break;
            }
        }
        return walkFarm(bot, packets, PChar, tick, fact, needy);
    }
    if (fact.kind == ms::Kind::Bcnm || (fact.kind == ms::Kind::Wait && circleOn))
    {
        return walkCircle(bot, packets, PChar, tick, fact, peers);
    }
    if (PChar->PBattlefield != nullptr)
    {
        return true;
    }
    switch (fact.kind)
    {
        case ms::Kind::GuardTalk:
        case ms::Kind::GuardTrade:
            return walkGuard(bot, packets, PChar, tick, fact);
        case ms::Kind::Npc:
            return walkNpc(bot, packets, PChar, tick, fact, fact.zone, spotAt(fact.x, fact.y, fact.z), fact.npc, fact.nItems > 0 && fact.fork == 0);
        case ms::Kind::Crystal:
            return walkCrystal(bot, packets, PChar, tick, fact);
        case ms::Kind::Rock:
            return walkRock(bot, packets, PChar, tick, fact);
        case ms::Kind::Shop:
            return walkShop(bot, packets, PChar, tick, fact);
        case ms::Kind::Area:
            return walkArea(bot, packets, PChar, tick, fact);
        case ms::Kind::ZoneIn:
            return walkZoneIn(bot, packets, PChar, tick, fact);
        case ms::Kind::Gizmo:
        case ms::Kind::PlaceOrbs:
        case ms::Kind::CollectOrbs:
            return walkGizmo(bot, packets, PChar, tick, fact);
        default:
            return true;
    }
}

void logStarted(Bot& bot, const char* reason);

void markFollow(Bot& bot, const uint8 nation)
{
    if (!bot.mission)
    {
        MissionTrip trip;
        trip.act    = MissionAct::Follow;
        trip.nation = nation;
        bot.mission = trip;
        logStarted(bot, "following");
        return;
    }
    if (bot.mission->act != MissionAct::Follow)
    {
        bot.mission->act      = MissionAct::Follow;
        bot.mission->seenInit = false;
        bot.mission->acted    = false;
        dropFocus(bot);
    }
}

auto leaderChar(CCharEntity* PChar) -> CCharEntity*
{
    if (PChar->PParty == nullptr)
    {
        return PChar;
    }
    auto* leader = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
    return leader != nullptr ? leader : PChar;
}

auto partyAllows(Bot& bot, CCharEntity* PChar) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return true;
    }
    auto* leader = leaderChar(PChar);
    if (leader == PChar)
    {
        return true;
    }
    auto* leadBot = missionBot(leader->id);
    if (leadBot == nullptr || !errandMate(bot, *leadBot) || nationId(leader) != nationId(PChar))
    {
        return false;
    }
    return true;
}

// Rank points. The guard is the conquest overseer in the home city, the NPC whose trade
// calls overseerOnTrade. Mission gate guards do not take crystals.
constexpr uint16 kRankFull = 4000;
constexpr uint32 kSignetOption = 1;

struct Overseer
{
    uint8       nation;
    uint16      zone;
    uint32      npc;
    float       x;
    float       y;
    float       z;
    uint16      event;
    const char* name;
};

constexpr Overseer kOverseers[] = {
    { 0, 230, 17719397u, -104.935f, 0.0f, -53.120f, 32762, "Aravoge_TK" },
    { 1, 234, 17735687u, -3.127f, -1.0f, -123.878f, 32761, "Crying_Wind_IM" },
    { 2, 241, 17764543u, 106.974f, -5.0f, -49.121f, 32759, "Harara_WW" },
};

struct CrystalRow
{
    uint16      id;
    uint8       worth;
    const char* name;
};

// Light and dark first: fewer of them reach the bar. The order is the preference.
constexpr CrystalRow kCrystals[] = {
    { 4102, 16, "light crystal" },    { 4103, 16, "dark crystal" },      { 4244, 16, "aurora crystal" },
    { 4245, 16, "twilight crystal" }, { 4096, 12, "fire crystal" },      { 4097, 12, "ice crystal" },
    { 4098, 12, "wind crystal" },     { 4099, 12, "earth crystal" },     { 4100, 12, "lightning crystal" },
    { 4101, 12, "water crystal" },    { 4238, 12, "inferno crystal" },   { 4239, 12, "glacier crystal" },
    { 4240, 12, "cyclone crystal" },  { 4241, 12, "terra crystal" },     { 4242, 12, "plasma crystal" },
    { 4243, 12, "torrent crystal" },
};

// Missions the runner will take that ask for a bar. Skippable 2-2 and 3-2 are not here.
struct RankBar
{
    uint8  mission;
    uint8  rank;
    uint16 crystals;
};

constexpr RankBar kBars[] = {
    { 3, 2, 9 }, { 5, 2, 42 }, { 10, 3, 12 }, { 12, 3, 48 }, { 13, 4, 36 }, { 15, 5, 44 },
};

struct Donation
{
    uint16      id{};
    uint8       slot{ 0xFF };
    uint32      qty{};
    const char* name{};
};

auto crystalRow(const uint16 id) -> const CrystalRow*
{
    for (const auto& row : kCrystals)
    {
        if (row.id == id)
        {
            return &row;
        }
    }
    return nullptr;
}

auto overseerFor(const uint8 nation) -> const Overseer*
{
    for (const auto& guard : kOverseers)
    {
        if (guard.nation == nation)
        {
            return &guard;
        }
    }
    return nullptr;
}

// Smallest integer rank-point total that passes getMissionRankPoints. The Lua compare is >= a float.
auto pointsFor(const uint8 rank, const uint16 crystals) -> uint16
{
    if (rank < 2 || crystals == 0)
    {
        return 0;
    }
    const double r    = rank;
    const double math = 0.372 * r * r - 1.62 * r + 6.2;
    if (math <= 0.0)
    {
        return 0;
    }
    const double need = 1024.0 * (static_cast<double>(crystals) - 0.25) / (3.0 * math);
    if (need <= 0.0)
    {
        return 0;
    }
    const auto up = std::ceil(need);
    if (up >= static_cast<double>(kRankFull))
    {
        return kRankFull;
    }
    return static_cast<uint16>(up);
}

auto rankBar(const CCharEntity* PChar) -> uint16
{
    if (PChar == nullptr)
    {
        return 0;
    }
    const auto nation = nationId(PChar);
    if (nation > 2)
    {
        return 0;
    }
    const auto rank = PChar->profile.rank[nation];
    if (rank < 2)
    {
        return 0;
    }
    const auto& log = missionLog(PChar, nation);
    for (const auto& row : kBars)
    {
        if (row.rank > rank)
        {
            break;
        }
        if (row.rank < rank || row.mission >= 64 || log.complete[row.mission])
        {
            continue;
        }
        return pointsFor(rank, row.crystals);
    }
    return 0;
}

auto pointsEach(const uint8 rank, const uint8 worth) -> uint32
{
    const int denom = static_cast<int>(rank) * 12 - static_cast<int>(worth);
    if (denom <= 0)
    {
        return 0;
    }
    return 4000u / static_cast<uint32>(denom);
}

// How many of this slot to put in the trade. The whole slot when that stays under the bar and under 4000.
// A larger slot is cut to the bar so the guard is not handed a full bar (conquest.lua refuses at 4000).
auto donationQty(const uint16 have, const uint16 need, const uint32 each, const uint32 stack) -> uint32
{
    if (each == 0 || stack == 0 || have >= need || have >= kRankFull)
    {
        return 0;
    }
    const uint32 gap = (static_cast<uint32>(need - have) + each - 1) / each;
    uint32       qty = stack < gap ? stack : gap;
    while (qty > 1 && static_cast<uint32>(have) + qty * each >= kRankFull)
    {
        --qty;
    }
    if (qty == 0)
    {
        return 0;
    }
    return qty;
}

auto findDonation(CCharEntity* PChar, const uint16 have, const uint16 need) -> Donation
{
    Donation none;
    auto*    bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr || have >= need || have >= kRankFull)
    {
        return none;
    }
    const auto rank = PChar->profile.rank[nationId(PChar)];
    Donation   best;
    int        bestPref = 100;
    uint32     bestStack = 0;
    for (uint8 slot = 0; slot < bag->GetSize(); ++slot)
    {
        const auto* item = bag->GetItem(slot);
        if (item == nullptr || item->isBusy() || item->getQuantity() == 0)
        {
            continue;
        }
        const auto* row = crystalRow(item->getID());
        if (row == nullptr)
        {
            continue;
        }
        const auto each = pointsEach(rank, row->worth);
        const auto qty  = donationQty(have, need, each, item->getQuantity());
        if (qty == 0)
        {
            continue;
        }
        const int pref = static_cast<int>(row - kCrystals);
        if (pref > bestPref || (pref == bestPref && item->getQuantity() <= bestStack))
        {
            continue;
        }
        best.id    = row->id;
        best.slot  = slot;
        best.qty   = qty;
        best.name  = row->name;
        bestPref   = pref;
        bestStack  = item->getQuantity();
    }
    return best;
}

void noteRank(Bot& bot, const uint16 have, const uint16 need)
{
    if (bot.rankSeenHave == have && bot.rankSeenNeed == need)
    {
        return;
    }
    bot.rankSeenHave = have;
    bot.rankSeenNeed = need;
    ShowInfoFmt("bots: {} rank points {}/{}", bot.name, have, need);
}

auto sendDonation(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const Overseer& guard, const Donation& gift) -> bool
{
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr || gift.qty == 0 || gift.slot == 0xFF)
    {
        return false;
    }
    const auto* item = bag->GetItem(gift.slot);
    if (item == nullptr || item->getID() != gift.id || item->getQuantity() < gift.qty || item->isBusy())
    {
        return false;
    }
    auto  packet = makePacket<GP_CLI_COMMAND_ITEM_TRANSFER>();
    auto* trade  = packet->as<GP_CLI_COMMAND_ITEM_TRANSFER>();
    trade->UniqueNo = guard.npc;
    trade->ActIndex = bot.mission->targid;
    for (uint8 i = 0; i < 10; ++i)
    {
        trade->ItemNumTbl[i]           = 0;
        trade->PropertyItemIndexTbl[i] = 0;
    }
    trade->ItemNumTbl[0]           = gift.qty;
    trade->PropertyItemIndexTbl[0] = gift.slot;
    trade->ItemNum                 = 1;
    const auto before = PChar->profile.rankpoints;
    send(bot, packets, *packet);
    if (PChar->profile.rankpoints == before)
    {
        return false;
    }
    ShowInfoFmt("bots: {} traded {} {} to {}", bot.name, gift.qty, gift.name, guard.name);
    return true;
}

auto stackRoom(CCharEntity* PChar, const uint16 id) -> bool
{
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr)
    {
        return false;
    }
    if (bag->GetFreeSlotsCount() > 0)
    {
        return true;
    }
    for (const auto slot : bag->SearchItems(id))
    {
        const auto* item = bag->GetItem(slot);
        if (item != nullptr && item->getQuantity() < item->getStackSize())
        {
            return true;
        }
    }
    return false;
}

auto canTakeCrystal(CCharEntity* PChar) -> bool
{
    for (const auto& row : kCrystals)
    {
        if (stackRoom(PChar, row.id))
        {
            return true;
        }
    }
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    return bag != nullptr && bag->GetFreeSlotsCount() > 0;
}

// Why a hunt in this zone would not produce a crystal. mob_entity.cpp DistributeRewards is the rule.
auto dropBlock(CCharEntity* PChar) -> const char*
{
    if (!canTakeCrystal(PChar))
    {
        return "bag full";
    }
    if (PChar->loc.zone == nullptr || PChar->StatusEffectContainer == nullptr)
    {
        return "no crystal drop";
    }
    const auto region = PChar->loc.zone->GetRegionID();
    const auto has    = [&](const xi::StatusEffect effect) { return PChar->StatusEffectContainer->HasStatusEffect(effect); };
    const auto sanction = region == xi::Region::WestAhtUrhgan || region == xi::Region::MamoolJaSavage || region == xi::Region::Halvung ||
                          region == xi::Region::Arrapago || region == xi::Region::Alzadaal;
    if (sanction)
    {
        return has(xi::StatusEffect::Sanction) ? "no crystal drop" : "no sanction";
    }
    const auto sigil = region == xi::Region::RonfaureFront || region == xi::Region::NorvallenFront || region == xi::Region::GustabergFront ||
                       region == xi::Region::DerflandFront || region == xi::Region::SarutabarutaFront || region == xi::Region::AragoneuFront ||
                       region == xi::Region::FauregandiFront || region == xi::Region::ValdeauniaFront;
    if (sigil)
    {
        return has(xi::StatusEffect::Sigil) ? "no crystal drop" : "no sigil";
    }
    if (region == xi::Region::AdoulinIslands || region == xi::Region::EastUlbuka)
    {
        return has(xi::StatusEffect::Ionis) ? "no crystal drop" : "no ionis";
    }
    if (!(region < xi::Region::TavnazianArchipelago))
    {
        return "no crystal drop";
    }
    if (conquest::GetRegionOwner(region) == xi::Nation::Beastmen)
    {
        return "beastmen hold the region";
    }
    if (!has(xi::StatusEffect::Signet))
    {
        return "no signet";
    }
    return "no crystal drop";
}

void rankPool(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool wants)
{
    auto* pool = PChar->PTreasurePool;
    if (pool == nullptr || pool->itemCount() == 0 || PChar->isInEvent() || PChar->PParty == nullptr || PChar->PParty->members.size() < 2)
    {
        return;
    }
    const auto& items = pool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        const auto id = items[slot].ID;
        if (id == 0 || crystalRow(id) == nullptr || pool->hasLottedItem(PChar, slot) || pool->hasPassedItem(PChar, slot))
        {
            continue;
        }
        if (wants && stackRoom(PChar, id))
        {
            auto  packet = makePacket<GP_CLI_COMMAND_TROPHY_ENTRY>();
            auto* lot    = packet->as<GP_CLI_COMMAND_TROPHY_ENTRY>();
            lot->TrophyItemIndex   = slot;
            lot->PropertyItemIndex = 0;
            send(bot, packets, *packet);
            return;
        }
        auto packet = makePacket<GP_CLI_COMMAND_TROPHY_ABSENCE>();
        packet->as<GP_CLI_COMMAND_TROPHY_ABSENCE>()->TrophyItemIndex = slot;
        send(bot, packets, *packet);
        return;
    }
}

struct RankMate
{
    Bot*         bot{};
    CCharEntity* ch{};
    bool         hold{};
    bool         signet{};
    bool         resting{};
    bool         leader{};
};

auto rankMates(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> std::vector<RankMate>
{
    std::vector<RankMate> mates;
    auto*                 leader = leaderChar(PChar);
    auto                  add    = [&](Bot& who, CCharEntity* ch) {
        if (ch == nullptr || nationId(ch) != nationId(PChar) || !endgameBot(who) || who.citizen || !sameCohort(bot, who))
        {
            return;
        }
        const auto need = rankBar(ch);
        const auto have = ch->profile.rankpoints;
        if (need == 0 || have >= need || have >= kRankFull)
        {
            return;
        }
        // Signet wears off; without it no crystal drops, so this bot must go back for it. Not mid-cutscene: the effect lands on event end.
        if (who.rankSignet && !ch->isInEvent() && ch->StatusEffectContainer != nullptr && !ch->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Signet))
        {
            who.rankSignet = false;
        }
        RankMate mate;
        mate.bot     = &who;
        mate.ch      = ch;
        mate.hold    = who.rankHold;
        mate.signet  = who.rankSignet;
        mate.resting = !who.mission && who.missionNext != timer::time_point{} && tick < who.missionNext;
        mate.leader  = ch == leader;
        mates.push_back(mate);
    };
    add(bot, PChar);
    if (PChar->PParty == nullptr)
    {
        return mates;
    }
    for (auto* member : PChar->PParty->members)
    {
        auto* ch = dynamic_cast<CCharEntity*>(member);
        if (ch == nullptr || ch == PChar)
        {
            continue;
        }
        auto* who = missionBot(ch->id);
        if (who == nullptr)
        {
            continue;
        }
        add(*who, ch);
    }
    return mates;
}

enum class RankRole : uint8
{
    Trade  = 1,
    Signet = 2,
    Farm   = 3,
    Wait   = 4,
};

// Leader first, then the lowest id. A resting bot is skipped so the next one can go.
auto firstMate(const std::vector<RankMate>& mates, const auto& pred) -> const RankMate*
{
    const RankMate* best = nullptr;
    for (const auto& mate : mates)
    {
        if (mate.resting || !pred(mate))
        {
            continue;
        }
        if (best == nullptr || mate.leader || (!best->leader && mate.ch->id < best->ch->id))
        {
            best = &mate;
        }
    }
    return best;
}

auto rankRole(Bot& bot, const std::vector<RankMate>& mates) -> RankRole
{
    if (const auto* holder = firstMate(mates, [](const RankMate& mate) { return mate.hold; }); holder != nullptr)
    {
        return holder->bot == &bot ? RankRole::Trade : RankRole::Wait;
    }
    if (const auto* needs = firstMate(mates, [](const RankMate& mate) { return !mate.signet; }); needs != nullptr)
    {
        return needs->bot == &bot ? RankRole::Signet : RankRole::Wait;
    }
    return RankRole::Farm;
}

void logPaused(Bot& bot, const char* reason)
{
    if (!bot.mission || bot.mission->yieldLogged || reason == nullptr)
    {
        return;
    }
    bot.mission->yieldLogged = true;
    ShowInfoFmt("bots: {} mission trip paused ({})", bot.name, reason);
}

void logStarted(Bot& bot, const char* reason)
{
    ShowInfoFmt("bots: {} mission trip started ({})", bot.name, reason != nullptr ? reason : "owns movement");
}

void ensureRank(Bot& bot, const uint8 nation)
{
    if (!bot.mission || !bot.mission->rank)
    {
        if (bot.mission)
        {
            dropTrip(bot);
        }
        MissionTrip trip;
        trip.rank   = true;
        trip.nation = nation;
        trip.act    = MissionAct::Walk;
        bot.mission = trip;
        logStarted(bot, "rank");
        return;
    }
    bot.mission->nation = nation;
    bot.mission->rank   = true;
}

void rankRest(Bot& bot, const timer::time_point tick, const std::string_view why)
{
    ShowInfoFmt("bots: {} rank points stopped: {}", bot.name, why);
    bot.rankHold = false;
    dropTrip(bot);
    bot.missionNext = tick + std::chrono::hours(1);
}

auto walkRank(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const bool trade) -> bool
{
    const auto* guard = overseerFor(nationId(PChar));
    if (guard == nullptr)
    {
        stopTrip(bot, tick, "NPC not found");
        return true;
    }
    ensureRank(bot, nationId(PChar));
    auto& trip = *bot.mission;
    trip.rankFarm  = {};
    trip.rankPause = {};
    if (!trade)
    {
        trip.expectCsid = guard->event;
        trip.option     = kSignetOption;
    }
    else
    {
        trip.expectCsid = 0;
        trip.option     = 0;
    }
    standUp(bot, packets, PChar);
    if (bot.sitting || (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing)))
    {
        return true;
    }
    dropSide(bot, packets, tick);
    const auto step = goTo(bot, packets, PChar, tick, guard->zone, spotAt(guard->x, guard->y, guard->z), kStand);
    if (step != Step::Arrived || !bot.mission)
    {
        return true;
    }
    if (!resolveNpc(*bot.mission, PChar, guard->npc))
    {
        stopTrip(bot, tick, "NPC not found");
        return true;
    }
    auto& live = *bot.mission;
    if (realPlayerNear(PChar, live.at))
    {
        if (live.playerAt == timer::time_point{})
        {
            live.playerAt = tick;
        }
        else if (tick - live.playerAt >= kPlayerWait)
        {
            backoff(bot, tick);
        }
        return true;
    }
    live.playerAt = {};
    if (otherBotNear(PChar, live.at))
    {
        return true;
    }
    if (trade)
    {
        const auto have = PChar->profile.rankpoints;
        const auto need = rankBar(PChar);
        const auto gift = findDonation(PChar, have, need);
        if (gift.qty == 0)
        {
            bot.rankHold = false;
            return true;
        }
        if (!sendDonation(bot, packets, PChar, *guard, gift))
        {
            stopTrip(bot, tick, "trade refused");
            return true;
        }
        const auto after = PChar->profile.rankpoints;
        noteRank(bot, after, need);
        bot.rankHold = false;
        if (!bot.mission)
        {
            return true;
        }
        bot.mission->acted  = false;
        bot.mission->looked = false;
        if (after >= need || after >= kRankFull)
        {
            dropTrip(bot);
            bot.missionNext = tick + checkGap();
        }
        return true;
    }
    if (moveMissionsOn() && talkTarget(PChar, live.npcId, live.targid) == nullptr)
    {
        if (!usable(PChar))
        {
            if (!live.talkWaitLogged)
            {
                live.talkWaitLogged = true;
                ShowInfoFmt("bots: {} waits to talk (zone)", bot.name);
            }
            return true;
        }
        if (live.npcId != 0)
        {
            if (const auto* far = PChar->GetEntity(live.targid, TYPE_NPC); far != nullptr && far->id == live.npcId && distance(PChar->loc.p, far->loc.p) > 6.0f)
            {
                if (!live.talkWaitLogged)
                {
                    live.talkWaitLogged = true;
                    ShowInfoFmt("bots: {} waits to talk (range)", bot.name);
                }
                walkTo(PChar, far->loc.p, kStand, tick, "mission");
                return true;
            }
        }
        if (live.actedAt == timer::time_point{})
        {
            live.actedAt = tick;
        }
        else if (tick - live.actedAt > kEventWait)
        {
            return eventMissed(bot, tick, live);
        }
        return true;
    }
    if (!live.acted)
    {
        sendTalk(bot, packets, live.npcId, live.targid);
        live.acted   = true;
        live.actedAt = tick;
        if (PChar->isInEvent() && PChar->currentEvent != nullptr)
        {
            return missionFinish(bot, packets, PChar, tick);
        }
        return true;
    }
    if (tick - live.actedAt > kEventWait)
    {
        return eventMissed(bot, tick, live);
    }
    return true;
}

auto onRankPoints(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!missionRankOn())
    {
        bot.rankHold = false;
        if (bot.mission && bot.mission->rank)
        {
            dropTrip(bot);
        }
        if (!bot.mission)
        {
            bot.missionNext = tick + checkGap();
        }
        return false;
    }
    if (!bot.mission && bot.missionNext != timer::time_point{} && tick < bot.missionNext)
    {
        return false;
    }
    const auto need = rankBar(PChar);
    const auto have = PChar->profile.rankpoints;
    if (need == 0 || have >= need || have >= kRankFull)
    {
        bot.rankHold = false;
        if (need > 0)
        {
            noteRank(bot, have, need);
        }
        if (bot.mission && bot.mission->rank)
        {
            dropTrip(bot);
        }
        if (!bot.mission)
        {
            bot.missionNext = tick + checkGap();
        }
        return false;
    }
    if (!usable(PChar))
    {
        return false;
    }
    noteRank(bot, have, need);
    const auto gift = findDonation(PChar, have, need);
    bot.rankHold    = gift.qty > 0;
    const auto mates = rankMates(bot, PChar, tick);
    const auto role  = rankRole(bot, mates);
    // This bot still needs the bar, so it lots a crystal. A full bag passes, and someone else can take it.
    rankPool(bot, packets, PChar, true);
    if (role == RankRole::Wait)
    {
        if (bot.mission && bot.mission->rank)
        {
            bot.mission->leftAt = {};
            bot.mission->hops   = 0;
            if (!PChar->isInEvent())
            {
                bot.mission->acted = false;
            }
            if (bot.mission->rankFarm != timer::time_point{} && bot.mission->rankPause == timer::time_point{})
            {
                bot.mission->rankPause = tick;
            }
        }
        return false;
    }
    if (role == RankRole::Farm)
    {
        // A bazaar is not a hunt. Fighting is: the camp clock keeps running through pulls.
        if (bot.bazaar || bot.auction)
        {
            if (bot.mission && bot.mission->rank && bot.mission->rankFarm != timer::time_point{} && bot.mission->rankPause == timer::time_point{})
            {
                bot.mission->rankPause = tick;
            }
            return false;
        }
        ensureRank(bot, nationId(PChar));
        auto& trip = *bot.mission;
        if (trip.rankPause != timer::time_point{})
        {
            trip.rankFarm += tick - trip.rankPause;
            trip.rankPause = {};
        }
        if (trip.rankFarm == timer::time_point{})
        {
            trip.rankFarm = tick;
        }
        const auto limit = std::chrono::minutes(static_cast<std::chrono::minutes::rep>(missionRankFarmMinutes()));
        if (tick - trip.rankFarm >= limit)
        {
            rankRest(bot, tick, dropBlock(PChar));
            return false;
        }
        return false;
    }
    if (fighting(PChar) || bot.bazaar || bot.auction)
    {
        return false;
    }
    return walkRank(bot, packets, PChar, tick, role == RankRole::Trade);
}

// --- job unlock quests. One table, the same walk as a mission. Packets only. ---

auto jobName(const uint8 job) -> const char*
{
    static constexpr std::array<const char*, 23> names = {
        "", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG", "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    return job < names.size() && names[job][0] != '\0' ? names[job] : "??";
}

// The_Road_to_Aht_Urhgan.lua beginnerList. tradeMatches wants every row, not one of them.
constexpr uint16 kRoadBeginner[] = { 537, 538, 539, 540, 541, 542 };

auto sameStep(const char* a, const char* b) -> bool;

auto factFrom(const ju::Step& step) -> ms::Fact
{
    ms::Fact fact{};
    fact.kind     = step.kind;
    fact.nation   = 255;
    fact.mission  = 255;
    fact.option   = step.option;
    fact.csid     = step.csid;
    fact.zone     = step.zone;
    fact.npc      = step.npc;
    fact.x        = step.x;
    fact.y        = step.y;
    fact.z        = step.z;
    fact.quiet    = step.quiet;
    fact.statusEq = 255;
    fact.name     = step.name;
    if (step.kind == ms::Kind::Npc)
    {
        if (step.item0 != 0)
        {
            fact.items[fact.nItems]  = step.item0;
            fact.counts[fact.nItems] = step.n0 == 0 ? 1 : step.n0;
            ++fact.nItems;
        }
        if (step.item1 != 0 && fact.nItems < 8)
        {
            fact.items[fact.nItems]  = step.item1;
            fact.counts[fact.nItems] = step.n1 == 0 ? 1 : step.n1;
            ++fact.nItems;
        }
        if (sameStep(step.name, "door road trade"))
        {
            for (const auto id : kRoadBeginner)
            {
                if (fact.nItems >= 8)
                {
                    break;
                }
                fact.items[fact.nItems]  = id;
                fact.counts[fact.nItems] = 1;
                ++fact.nItems;
            }
        }
    }
    return fact;
}

auto factsOf(const ju::Step* rows, const std::size_t n) -> std::vector<ms::Fact>
{
    std::vector<ms::Fact> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        out.push_back(factFrom(rows[i]));
    }
    return out;
}

auto jobFactRows() -> const std::vector<ms::Fact>&
{
    static const auto rows = factsOf(ju::kSteps, std::size(ju::kSteps));
    return rows;
}

auto doorFactRows() -> const std::vector<ms::Fact>&
{
    static const auto rows = factsOf(jx::kDoors, std::size(jx::kDoors));
    return rows;
}

auto exFactRows() -> const std::vector<ms::Fact>&
{
    static const auto rows = factsOf(jx::kSteps, std::size(jx::kSteps));
    return rows;
}

auto jobRainbow() -> ms::Fact*
{
    static ms::Fact fact{};
    static bool     init = false;
    if (!init)
    {
        fact.kind     = ms::Kind::ZoneIn;
        fact.nation   = 255;
        fact.mission  = 255;
        fact.statusEq = 255;
        fact.name     = "rainbow light";
        init          = true;
    }
    return &fact;
}

auto jobOpen(const CCharEntity* PChar, const uint8 job) -> bool
{
    return job != 0 && job < MAX_JOBTYPE && (PChar->jobs.unlocked & (1u << job)) != 0 && PChar->jobs.job[job] > 0;
}

auto charAt(CCharEntity* PChar, const char* name) -> int32
{
    if (name == nullptr || name[0] == '\0')
    {
        return 0;
    }
    return PChar->getCharVar(name);
}

auto sameStep(const char* a, const char* b) -> bool
{
    return a != nullptr && b != nullptr && std::strcmp(a, b) == 0;
}

// Sunshine counts as none. Auroras and gloom are not a rainbow light.
auto weatherBit(CZone* zone) -> int
{
    if (zone == nullptr)
    {
        return -1;
    }
    switch (static_cast<uint16>(zone->weather().current()))
    {
        case 0:
        case 1:
            return 0;
        case 4:
        case 5:
            return 1;
        case 12:
        case 13:
            return 2;
        case 10:
        case 11:
            return 3;
        case 8:
        case 9:
            return 4;
        case 14:
        case 15:
            return 5;
        case 6:
        case 7:
            return 6;
        default:
            return -1;
    }
}

auto mobAlive(const uint32 id) -> CMobEntity*
{
    auto* mob = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(id, TYPE_MOB));
    if (mob == nullptr || mob->isDead() || mob->PAI == nullptr || !mob->PAI->IsSpawned())
    {
        return nullptr;
    }
    return mob;
}

auto vanaDay() -> uint32
{
    return vanadiel_time::count_days(vanadiel_time::now().time_since_epoch());
}

// Stock Chocobo's Wounds stores GetSystemTime()+45. The era module stores VanadielUniqueDay()
// and refuses the next feed while that day is still today. A day number is far below unix time.
auto woundsWaiting(const int32 timed) -> bool
{
    constexpr int32 kUnixFloor = 100000000;
    if (timed > kUnixFloor)
    {
        return timed > static_cast<int32>(std::time(nullptr));
    }
    return timed > 0 && vanaDay() <= static_cast<uint32>(timed);
}

auto mustZoneKey(const char* name) -> const char*
{
    if (sameStep(name, "door road item wait") || sameStep(name, "door road item permit") || sameStep(name, "door road gil wait") ||
        sameStep(name, "door road gil permit"))
    {
        return "Quest[3][91]mustZone";
    }
    if (sameStep(name, "blu wait") || sameStep(name, "blu hint") || sameStep(name, "blu quiz"))
    {
        return "Quest[6][5]mustZone";
    }
    return nullptr;
}

// True while a zone is still required, or the Vanadiel day timer is still in the future.
// A timer of 0 has not been set. That is not a wait.
auto dayPending(CCharEntity* PChar, const ju::Step& step) -> bool
{
    const auto timer = charAt(PChar, step.also);
    const auto* zone = mustZoneKey(step.name);
    const bool zoned = zone != nullptr && charAt(PChar, zone) != 0;
    const bool early = timer != 0 && static_cast<uint32>(timer) > vanaDay();
    return zoned || early;
}

auto missionIs(const CCharEntity* PChar, const uint8 log, const uint16 current) -> bool
{
    return missionLog(PChar, log).current == current;
}

auto exReady(CCharEntity* PChar, const ju::Step& step) -> bool
{
    if ((step.flags & ju::kGilHave) != 0 && gilCount(PChar) < step.arg)
    {
        return false;
    }
    if (sameStep(step.name, "door road items") && gilCount(PChar) >= 500000)
    {
        return false;
    }
    if ((step.flags & ju::kDayWait) != 0 && !dayPending(PChar, step))
    {
        return false;
    }
    if ((step.flags & ju::kDayDone) != 0 && dayPending(PChar, step))
    {
        return false;
    }
    if ((step.flags & ju::kQuiz) != 0 && dayPending(PChar, step))
    {
        return false;
    }
    const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
    if (sameStep(step.name, "sandoria soil") && nation != 0)
    {
        return false;
    }
    if (sameStep(step.name, "bastok soil") && nation != 1)
    {
        return false;
    }
    if (sameStep(step.name, "windurst soil") && nation != 2)
    {
        return false;
    }
    if ((sameStep(step.name, "sandoria soil") || sameStep(step.name, "bastok soil") || sameStep(step.name, "windurst soil")) &&
        charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(2290)))
    {
        return false;
    }
    if (sameStep(step.name, "door maw") && !missionIs(PChar, 5, 0))
    {
        return false;
    }
    if (sameStep(step.name, "door rumors") && !missionIs(PChar, 12, 0))
    {
        return false;
    }
    if (sameStep(step.name, "door fount") && (!missionIs(PChar, 12, 1) || charAt(PChar, "SOA") != 0))
    {
        return false;
    }
    if (sameStep(step.name, "door charter") && (!missionIs(PChar, 12, 1) || charAt(PChar, "SOA") != 1))
    {
        return false;
    }
    if (sameStep(step.name, "door onward") && (!missionIs(PChar, 12, 3) || missionStatus(PChar, 12) != 0))
    {
        return false;
    }
    if (sameStep(step.name, "door ceizak") && (!missionIs(PChar, 12, 3) || missionStatus(PChar, 12) != 1))
    {
        return false;
    }
    if (sameStep(step.name, "door heartwings") && !missionIs(PChar, 12, 5))
    {
        return false;
    }
    return true;
}

auto stepReady(CCharEntity* PChar, const ju::Step& step) -> bool
{
    if (step.status != ju::kAnyState && charutils::getQuestStatus(PChar, step.log, step.quest) != step.status)
    {
        return false;
    }
    if (step.preLog != ju::kNoPre && charutils::getQuestStatus(PChar, step.preLog, step.preQuest) != 2)
    {
        return false;
    }
    if (step.varEq >= 0 && charAt(PChar, step.var) != step.varEq)
    {
        return false;
    }
    if (step.varLt >= 0 && charAt(PChar, step.var) >= step.varLt)
    {
        return false;
    }
    if (step.varGe >= 0 && charAt(PChar, step.var) < step.varGe)
    {
        return false;
    }
    if (step.also != nullptr && step.alsoEq >= 0 && charAt(PChar, step.also) != step.alsoEq)
    {
        return false;
    }
    if (step.needKi != 0 && !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(step.needKi)))
    {
        return false;
    }
    if (step.needKi2 != 0 && !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(step.needKi2)))
    {
        return false;
    }
    if (step.lackKi != 0 && charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(step.lackKi)))
    {
        return false;
    }
    if (step.lackItem != 0 && inventoryCount(PChar, step.lackItem) > 0)
    {
        return false;
    }
    auto need = step.level;
    if (need == ju::kLevelAdv)
    {
        need = settings::get<uint8>("main.ADVANCED_JOB_LEVEL");
    }
    if (need != 0 && PChar->GetMLevel() < need)
    {
        return false;
    }

    const auto  now   = static_cast<int32>(std::time(nullptr));
    const char* clock = step.var;
    if ((step.flags & (ju::kTimerWait | ju::kTimerLive | ju::kTimerDone)) != 0 && step.also != nullptr && step.alsoEq < 0)
    {
        clock = step.also;
    }
    const auto timed = charAt(PChar, clock);
    if ((step.flags & ju::kTimerWait) != 0 && woundsWaiting(timed))
    {
        return false;
    }
    if ((step.flags & ju::kTimerLive) != 0 && (timed == 0 || timed < now))
    {
        return false;
    }
    if ((step.flags & ju::kTimerDone) != 0 && (timed == 0 || timed > now))
    {
        return false;
    }
    if ((step.flags & ju::kBitOff) != 0 && (charAt(PChar, step.var) & static_cast<int32>(step.arg)) != 0)
    {
        return false;
    }
    if ((step.flags & ju::kBitOn) != 0 && (charAt(PChar, step.var) & static_cast<int32>(step.arg)) == 0)
    {
        return false;
    }
    if ((step.flags & ju::kNight) != 0)
    {
        const auto vana = vanadiel_time::get_hour() * 100 + vanadiel_time::get_minute();
        if (!(vana > 2130 || vana <= 540))
        {
            return false;
        }
    }
    // qm2 refreshes the dew timer. While that timer is live the next row clicks qm3.
    if (sameStep(step.name, "squire pool"))
    {
        const auto dew = charAt(PChar, "Quest[0][19]Timer");
        if (dew != 0 && dew >= now)
        {
            return false;
        }
    }
    // The fang click is the later row. Following the cat while the timer is live never clicks the bones.
    if ((step.flags & ju::kSaber) != 0)
    {
        const auto fang = charAt(PChar, "Quest[2][31]Timer");
        if (fang != 0 && fang >= now)
        {
            return false;
        }
    }
    if (step.kind == ms::Kind::Nm && step.npc != 0 && mobAlive(step.npc) == nullptr)
    {
        return false;
    }
    if (sameStep(step.name, "spawn forger") && inventoryCount(PChar, 1151) == 0)
    {
        return false;
    }
    if (sameStep(step.name, "spawn treant") && inventoryCount(PChar, 1198) == 0)
    {
        return false;
    }
    if (sameStep(step.name, "oriental steel again") && inventoryCount(PChar, 1152) > 0)
    {
        return false;
    }
    if (sameStep(step.name, "sprig again") && inventoryCount(PChar, 1153) > 0)
    {
        return false;
    }
    if (!exReady(PChar, step))
    {
        return false;
    }
    return true;
}

auto rowsFor(const uint8 job) -> bool
{
    if (job >= 16 && job <= 22)
    {
        return jobUnlocksExOn();
    }
    for (const auto& step : ju::kSteps)
    {
        if (step.job == job)
        {
            return true;
        }
    }
    return false;
}

// The sword has to be in the main hand before a finishing blow counts.
auto wearMain(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint16 itemId) -> bool
{
    const auto* worn = PChar->getEquip(SLOT_MAIN);
    if (worn != nullptr && worn->getID() == itemId)
    {
        return true;
    }
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr)
    {
        return false;
    }
    const uint8 slot = bag->SearchItem(itemId);
    if (slot == ERROR_SLOTID)
    {
        return false;
    }
    auto  packet = makePacket<GP_CLI_COMMAND_EQUIP_SET>();
    auto* gear   = packet->as<GP_CLI_COMMAND_EQUIP_SET>();
    gear->PropertyItemIndex = slot;
    gear->EquipKind         = static_cast<uint8>(SLOT_MAIN);
    gear->Category          = static_cast<uint8>(xi::Container::Inventory);
    send(bot, packets, *packet);
    return false;
}

enum class Hop : uint8
{
    None  = 0, // this region is already the right one
    Busy  = 1, // the tick was used walking, talking, or waiting
    Yield = 2, // let the rest of think run
};

struct MawSpot
{
    uint16 zone;
    uint32 npc;
    float  x;
    float  y;
    float  z;
    uint16 cs;
};

constexpr MawSpot kMawPresent[3] = {
    { 105, 17207856u, -45.147f, 0.056f, 436.919f, 910 },
    { 110, 17228364u, -201.984f, 7.999f, 358.013f, 904 },
    { 120, 17269244u, 372.226f, 9.239f, -223.676f, 904 },
};

constexpr MawSpot kMawPast[3] = {
    { 84, 17122133u, -45.147f, 0.056f, 436.919f, 101 },
    { 91, 17150745u, -201.984f, 7.999f, 358.013f, 102 },
    { 98, 17179342u, 372.226f, 9.239f, -223.676f, 102 },
};

auto zoneNum(const CCharEntity* PChar) -> uint16
{
    return static_cast<uint16>(PChar->getZone());
}

auto toauZone(const uint16 zone) -> bool
{
    return zone == 46 || zone == 47 || zone == 48 || (zone >= 50 && zone <= 69) || (zone >= 72 && zone <= 79);
}

auto pastZone(const uint16 zone) -> bool
{
    return (zone >= 80 && zone <= 85) || (zone >= 87 && zone <= 92) || (zone >= 94 && zone <= 99) || zone == 136 || zone == 137 || zone == 138 ||
           zone == 155 || zone == 156 || zone == 164 || zone == 171 || zone == 175;
}

auto adoulinZone(const uint16 zone) -> bool
{
    return zone >= 256 && zone <= 273;
}

auto doorGroup(const uint8 job) -> uint8
{
    if (job <= 18)
    {
        return 16;
    }
    if (job <= 20)
    {
        return 19;
    }
    return 21;
}

auto doorOpen(CCharEntity* PChar, const uint8 job) -> bool
{
    if (job >= 16 && job <= 18)
    {
        return charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(781));
    }
    if (job == 19 || job == 20)
    {
        return charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(910));
    }
    if (job == 21 || job == 22)
    {
        return missionLog(PChar, 12).current >= 6;
    }
    return true;
}

auto mawOwned(const CCharEntity* PChar) -> int
{
    const auto bits = PChar->teleport.pastMaw;
    for (int i = 0; i < 3; ++i)
    {
        if ((bits & (1u << i)) != 0)
        {
            return i;
        }
    }
    return -1;
}

auto plateaAttuned(const CCharEntity* PChar) -> bool
{
    return (PChar->teleport.waypoints.access[0] & 1u) != 0;
}

auto npcFact(const uint16 zone, const uint32 npc, const float x, const float y, const float z, const uint16 cs, const uint32 option, const uint16 item,
             const uint8 qty, const uint8 quiet, const char* name) -> ms::Fact
{
    ms::Fact fact{};
    fact.kind     = ms::Kind::Npc;
    fact.nation   = 255;
    fact.mission  = 255;
    fact.statusEq = 255;
    fact.zone     = zone;
    fact.npc      = npc;
    fact.x        = x;
    fact.y        = y;
    fact.z        = z;
    fact.csid     = cs;
    fact.option   = option;
    fact.quiet    = quiet;
    fact.name     = name;
    if (item != 0)
    {
        fact.items[0]  = item;
        fact.counts[0] = qty == 0 ? 1 : qty;
        fact.nItems    = 1;
    }
    return fact;
}

// A ferry, maw, or waypoint leg keeps the quest step's index, so retarget never sees the change.
// The next talk would otherwise inherit acted and a used talk retry.
auto beginHopLeg(MissionTrip& trip, const char* leg) -> void
{
    if (trip.hopLeg != nullptr && leg != nullptr && std::strcmp(trip.hopLeg, leg) == 0)
    {
        return;
    }
    trip.hopLeg         = leg;
    trip.acted          = false;
    trip.actedAt        = {};
    trip.talkTries      = 0;
    trip.defaultRetalks = 0;
    trip.looked         = false;
    trip.talkWaitLogged = false;
}

// walkNpc, not runFact. runFact's retarget would replace the step index with 0xFFFF for a fact that is not in a table.
auto hopNpc(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact, const uint16 index) -> Hop
{
    if (!bot.mission)
    {
        return Hop::Yield;
    }
    beginHopLeg(*bot.mission, fact.name);
    bot.mission->fact      = index;
    bot.mission->jobUpdate = false;
    walkNpc(bot, packets, PChar, tick, fact, fact.zone, spotAt(fact.x, fact.y, fact.z), fact.npc, fact.nItems > 0);
    return Hop::Busy;
}

auto chargeKinetic(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const uint16 index, const bool inAdoulin) -> Hop
{
    if (charutils::GetPoints(PChar, "kinetic_unit") >= 15)
    {
        return Hop::None;
    }
    if (bot.wantItem == 4099 || bot.wantedItem == 4099 || bot.shop || bot.gather || bot.crafting || bot.fishing)
    {
        return Hop::Yield;
    }
    if (inventoryCount(PChar, 4099) < 1)
    {
        if (PChar->PParty != nullptr)
        {
            // A formed cohort party stays. A party that is still one member leaves and fetches the crystal.
            if (holdsCohortParty(bot, PChar))
            {
                return Hop::Yield;
            }
            leaveParty(bot, packets);
        }
        const auto took = seekPlayerItem(bot, packets, PChar, 4099, 1, tick);
        if (took < 0)
        {
            ShowInfoFmt("bots: {} job quest stopped: no source for item {}", bot.name, 4099);
            bot.jobNext = tick + std::chrono::hours(1);
            dropTrip(bot);
        }
        return Hop::Yield;
    }
    const auto fact = inAdoulin ? npcFact(256, 17825973u, 5.685f, 0.0f, -5.640f, 0, 0, 4099, 1, 1, "waypoint charge")
                                : npcFact(245, 17780960u, -34.922f, 0.0f, -30.966f, 0, 0, 4099, 1, 1, "waypoint charge");
    return hopNpc(bot, packets, PChar, tick, fact, index);
}

auto waypointHop(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const uint16 index, const bool toAdoulin) -> Hop
{
    if (toAdoulin && !plateaAttuned(PChar))
    {
        if (bot.jobNoted != bot.jobWant)
        {
            ShowInfoFmt("bots: {} {} blocked (waypoint not attuned)", bot.name, jobName(bot.jobWant));
            bot.jobNoted = bot.jobWant;
        }
        bot.jobNext = tick + std::chrono::hours(1);
        dropTrip(bot);
        return Hop::Yield;
    }
    if (!toAdoulin && !plateaAttuned(PChar))
    {
        if (zoneNum(PChar) != 256)
        {
            goTo(bot, packets, PChar, tick, 256, spotAt(5.685f, 0.0f, -5.640f), kStand);
            return Hop::Busy;
        }
        const auto fact = npcFact(256, 17825973u, 5.685f, 0.0f, -5.640f, 0, 0, 0, 0, 1, "waypoint attune");
        return hopNpc(bot, packets, PChar, tick, fact, index);
    }
    const auto charged = chargeKinetic(bot, packets, PChar, tick, index, !toAdoulin);
    if (charged != Hop::None)
    {
        return charged;
    }
    if (toAdoulin)
    {
        if (zoneNum(PChar) != 245)
        {
            goTo(bot, packets, PChar, tick, 245, spotAt(-34.922f, 0.0f, -30.966f), kStand);
            return Hop::Busy;
        }
        const auto fact = npcFact(245, 17780960u, -34.922f, 0.0f, -30.966f, 10121, 1, 0, 0, 0, "waypoint to adoulin");
        return hopNpc(bot, packets, PChar, tick, fact, index);
    }
    if (zoneNum(PChar) != 256)
    {
        goTo(bot, packets, PChar, tick, 256, spotAt(5.685f, 0.0f, -5.640f), kStand);
        return Hop::Busy;
    }
    const auto fact = npcFact(256, 17825973u, 5.685f, 0.0f, -5.640f, 5000, 100, 0, 0, 0, "waypoint to jeuno");
    return hopNpc(bot, packets, PChar, tick, fact, index);
}

auto mawHop(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const uint16 index, const bool toPast) -> Hop
{
    const auto bit = mawOwned(PChar);
    if (bit < 0)
    {
        if (bot.jobNoted != bot.jobWant)
        {
            ShowInfoFmt("bots: {} {} blocked (no cavernous maw)", bot.name, jobName(bot.jobWant));
            bot.jobNoted = bot.jobWant;
        }
        bot.jobNext = tick + std::chrono::hours(1);
        dropTrip(bot);
        return Hop::Yield;
    }
    const auto& spot = toPast ? kMawPresent[bit] : kMawPast[bit];
    if (zoneNum(PChar) != spot.zone)
    {
        goTo(bot, packets, PChar, tick, spot.zone, spotAt(spot.x, spot.y, spot.z), kStand);
        return Hop::Busy;
    }
    const auto fact = npcFact(spot.zone, spot.npc, spot.x, spot.y, spot.z, spot.cs, 1, 0, 0, 0, "maw warp");
    return hopNpc(bot, packets, PChar, tick, fact, index);
}

// toToau boards at Mhaura. The return boards at Whitegate: Tazhaal sells the same ticket, and
// cutscene 200 there is only the ship to Mhaura (zone 47). Al Zahbi has no ferry dock.
auto ferryHop(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const uint16 index, const bool toToau) -> Hop
{
    if (!charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(101)))
    {
        if (gilCount(PChar) < 100)
        {
            if (bot.jobNoted != bot.jobWant)
            {
                ShowInfoFmt("bots: {} {} blocked (ferry ticket needs 100 gil)", bot.name, jobName(bot.jobWant));
                bot.jobNoted = bot.jobWant;
            }
            bot.jobNext = tick + std::chrono::hours(1);
            dropTrip(bot);
            return Hop::Yield;
        }
        const auto fact = toToau ? npcFact(249, 17797172u, 45.441f, -7.999f, 39.381f, 221, 333, 0, 0, 0, "ferry ticket")
                                 : npcFact(50, 16982032u, -5.195f, 0.0f, -98.966f, 221, 333, 0, 0, 0, "ferry return");
        return hopNpc(bot, packets, PChar, tick, fact, index);
    }
    const auto zone = toToau ? static_cast<uint16>(249) : static_cast<uint16>(50);
    const auto at   = toToau ? spotAt(0.0f, 0.0f, -8.0f) : spotAt(-21.65f, 0.0f, -153.1f);
    if (goTo(bot, packets, PChar, tick, zone, at, kStand) != Step::Arrived)
    {
        return Hop::Busy;
    }
    if (bot.mission)
    {
        bot.mission->fact       = index;
        bot.mission->expectCsid = 200;
        bot.mission->option     = 0;
        bot.mission->jobUpdate  = false;
    }
    return Hop::Busy;
}

// Chocobos and outposts are not in the zone graph. A job trip still boards the ToAU ferry itself.
// MOVE_SHIPS puts ferries, airships, and the spire and Delkfutt exits on the route planner.
auto ensureReach(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ju::Step& step, const uint16 index) -> Hop
{
    if (!bot.mission)
    {
        return Hop::Yield;
    }
    bot.mission->fact = index;
    const auto here   = zoneNum(PChar);
    const auto dest   = step.zone;
    // Open sea. Zone 46 docks at Whitegate, zone 47 at Mhaura. Neither has a path off the deck.
    if (here == 46 || here == 47)
    {
        return Hop::Busy;
    }
    // Platea is attuned by talking to it. Do that on arrival, before a death or another
    // walk can leave Adoulin with the bit still clear.
    if (here == 256 && !plateaAttuned(PChar))
    {
        const auto fact = npcFact(256, 17825973u, 5.685f, 0.0f, -5.640f, 0, 0, 0, 0, 1, "waypoint attune");
        return hopNpc(bot, packets, PChar, tick, fact, index);
    }
    if (pastZone(here) && !pastZone(dest))
    {
        return mawHop(bot, packets, PChar, tick, index, false);
    }
    if (adoulinZone(here) && !adoulinZone(dest))
    {
        return waypointHop(bot, packets, PChar, tick, index, false);
    }
    // The maw and the Jeuno waypoint are not reachable from Aht Urhgan. Leave first.
    if (toauZone(here) && !toauZone(dest) && !pastZone(here) && !adoulinZone(here))
    {
        return ferryHop(bot, packets, PChar, tick, index, false);
    }
    if (!adoulinZone(here) && adoulinZone(dest) && !pastZone(here) && missionLog(PChar, 12).current >= 6)
    {
        return waypointHop(bot, packets, PChar, tick, index, true);
    }
    if (pastZone(dest) && !pastZone(here) && !adoulinZone(here))
    {
        return mawHop(bot, packets, PChar, tick, index, true);
    }
    if (toauZone(dest) && !toauZone(here) && !pastZone(here) && !adoulinZone(here))
    {
        return ferryHop(bot, packets, PChar, tick, index, true);
    }
    return Hop::None;
}

auto hourUp(const CCharEntity* PChar) -> bool
{
    auto* fx = PChar->StatusEffectContainer.get();
    if (fx == nullptr)
    {
        return false;
    }
    return fx->HasStatusEffect(xi::StatusEffect::Manafont) || fx->HasStatusEffect(xi::StatusEffect::Chainspell) ||
           fx->HasStatusEffect(xi::StatusEffect::AstralFlow) || fx->HasStatusEffect(xi::StatusEffect::AzureLore);
}

auto walkSpecial(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ju::Step& step, const uint16 index) -> Hop
{
    if (!bot.mission)
    {
        return Hop::Yield;
    }
    if ((step.flags & ju::kDayWait) != 0)
    {
        bot.mission->fact = index;
        const auto* key   = mustZoneKey(step.name);
        if (key != nullptr && charAt(PChar, key) != 0 && zoneNum(PChar) == step.zone)
        {
            if (step.zone == 50)
            {
                goTo(bot, packets, PChar, tick, 48, spotAt(-106.296f, -0.014f, 60.016f), kStand);
            }
            else if (step.zone == 245)
            {
                goTo(bot, packets, PChar, tick, 244, spotAt(-54.045f, 0.0f, 100.996f), kStand);
            }
        }
        return Hop::Busy;
    }
    if (sameStep(step.name, "luopan rest"))
    {
        bot.mission->fact = index;
        if (goTo(bot, packets, PChar, tick, 261, spotAt(357.819f, 0.0f, -250.201f), kStand) != Step::Arrived)
        {
            return Hop::Busy;
        }
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        if (PChar->StatusEffectContainer == nullptr || !PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
        {
            auto  packet = makePacket<GP_CLI_COMMAND_CAMP>();
            packet->as<GP_CLI_COMMAND_CAMP>()->Mode = static_cast<uint32_t>(GP_CLI_COMMAND_CAMP_MODE::On);
            send(bot, packets, *packet);
        }
        return Hop::Busy;
    }
    if (sameStep(step.name, "scholar hour"))
    {
        bot.mission->fact = index;
        if (goTo(bot, packets, PChar, tick, step.zone, spotAt(step.x, step.y, step.z), kStand) != Step::Arrived)
        {
            return Hop::Busy;
        }
        if (hourUp(PChar))
        {
            return Hop::None;
        }
        const uint16 hours[] = { static_cast<uint16>(ABILITY_MANAFONT), static_cast<uint16>(ABILITY_CHAINSPELL),
                                 static_cast<uint16>(ABILITY_ASTRAL_FLOW), static_cast<uint16>(ABILITY_AZURE_LORE) };
        uint16 known = 0;
        for (const auto id : hours)
        {
            if (charutils::hasAbility(PChar, id))
            {
                known = id;
                break;
            }
        }
        if (known == 0)
        {
            if (bot.jobNoted != step.job)
            {
                ShowInfoFmt("bots: {} {} blocked (needs manafont, chainspell, astral flow, or azure lore)", bot.name, jobName(step.job));
                bot.jobNoted = step.job;
            }
            bot.jobNext = tick + std::chrono::hours(1);
            dropTrip(bot);
            return Hop::Yield;
        }
        if (PChar->PRecastContainer != nullptr)
        {
            if (auto* ability = ability::GetAbility(known); ability != nullptr)
            {
                const auto recastId = ability->getRecastId();
                if (PChar->PRecastContainer->HasRecast(xi::RecastType::Ability, recastId, 0s))
                {
                    const auto* recast = PChar->PRecastContainer->GetRecast(xi::RecastType::Ability, recastId);
                    const auto  ready  = recast != nullptr ? recast->TimeStamp + recast->RecastTime : tick + std::chrono::hours(1);
                    if (tick < ready)
                    {
                        ShowInfoFmt("bots: {} {} waits (one-hour ability on recast)", bot.name, jobName(step.job));
                        bot.jobNext = ready;
                        dropTrip(bot);
                        return Hop::Yield;
                    }
                    // The timer has finished and Check() has not cleared the recast. Sending would be rejected.
                    return Hop::Busy;
                }
            }
        }
        useAbility(bot, packets, known, PChar);
        return Hop::Busy;
    }
    if (sameStep(step.name, "door ceizak") && zoneNum(PChar) != 261)
    {
        bot.mission->fact = index;
        if (zoning(PChar))
        {
            return Hop::Busy;
        }
        if (bot.jobNoted != bot.jobWant)
        {
            ShowInfoFmt("bots: {} {} blocked (not in Ceizak)", bot.name, jobName(bot.jobWant));
            bot.jobNoted = bot.jobWant;
        }
        bot.jobNext = tick + std::chrono::hours(1);
        dropTrip(bot);
        return Hop::Yield;
    }
    return Hop::None;
}

// The finish gives an item. A full bag leaves the quest on this row, and the talk repeats.
auto rewardRoom(const ju::Step& step) -> int
{
    if (sameStep(step.name, "geomancer unlock"))
    {
        return 2;
    }
    if (sameStep(step.name, "puppet unlock") || sameStep(step.name, "rune reward") || sameStep(step.name, "rune reward again"))
    {
        return 1;
    }
    return 0;
}

// Chocobo's Wounds writes Quest[3][4]Prog in the same finish as addQuest. Prog is a char var.
// The accepted bit is chars.quests, which is what getQuestStatus reads. A reload can keep Prog
// and a clear bit, so the accept row matches and the feed rows (status 1) never do. Put the bit
// back at most once an hour, the same write as addQuest, and log that restore once. A bit that is
// clear again inside that hour is not written again: log the drop once, remember it, and tell
// the caller to leave the licence trip down for the hop window.
// True when the licence trip should wait out the hop window.
auto keepWoundsStatus(CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || charutils::getQuestStatus(PChar, 3, 4) != 0)
    {
        return false;
    }
    const auto prog = PChar->getCharVar("Quest[3][4]Prog");
    if (prog < 1)
    {
        return false;
    }

    struct Row
    {
        timer::time_point restored{};
        bool              stop{};
        bool              dropLogged{};
        bool              restoreLogged{};
    };
    static std::map<uint32, Row> rows;
    auto& row = rows[PChar->id];
    if (row.stop)
    {
        return true;
    }
    // Restored this hour, and the bit is already clear. Another save would run on every pass.
    if (row.restored != timer::time_point{} && tick < row.restored + std::chrono::hours(1))
    {
        row.stop = true;
        if (!row.dropLogged)
        {
            ShowInfoFmt("bots: {} chocobo's wounds bit keeps dropping (Prog {})", PChar->getName(), prog);
            row.dropLogged = true;
        }
        return true;
    }

    PChar->m_questLog[3].current[4 / 8] |= static_cast<uint8>(1u << (4 % 8));
    charutils::SaveQuestsList(PChar);
    row.restored = tick;
    if (!row.restoreLogged)
    {
        ShowInfoFmt("bots: {} restores chocobo's wounds quest bit (Quest[3][4]Prog {})", PChar->getName(), prog);
        row.restoreLogged = true;
    }
    return false;
}

// Prog 1 through 6 each trade one clump. The row's varEq is the prog this feed is on.
auto gausebitGoal(const ju::Step& step) -> uint8
{
    if (step.item0 != kGausebitWildgrass || step.varEq < 1 || step.varEq > 6)
    {
        return 1;
    }
    return static_cast<uint8>(7 - step.varEq);
}

// flies 0: too high. flies > 0: the crane line. flies < 0: no loaded source.
// party false sends no partySay. stopSolo logs the stop line when nothing was said and flies <= 0.
// negativeAsCrane says the crane line for flies < 0 (the cohort-party stop does).
// noteHour arms the job and licence clocks. A grassAskAt hour stays with the caller.
void askGrass(Bot& bot, const timer::time_point tick, const int flies, const bool party, const bool noteHour, const bool stopSolo, const bool negativeAsCrane)
{
    const bool tooHigh = flies == 0;
    const bool crane   = flies > 0 || (negativeAsCrane && flies < 0);
    if (party && (tooHigh || crane))
    {
        partySay(bot, tooHigh ? "need gausebit wildgrass, the flies in Meriphataud are too high for me"
                              : "need gausebit wildgrass from the crane flies in Meriphataud");
        ShowInfoFmt("bots: {} asks the party for gausebit wildgrass", bot.name);
    }
    else if (stopSolo && flies <= 0)
    {
        if (flies == 0)
        {
            ShowInfoFmt("bots: {} job quest stopped: gausebit wildgrass is above this level", bot.name);
        }
        else
        {
            ShowInfoFmt("bots: {} job quest stopped: no source for item {}", bot.name, kGausebitWildgrass);
        }
    }
    if (noteHour)
    {
        noteGrassHour(bot, tick);
    }
}

// The hour from part 1. A party whose flies are above this bot is asked instead of walked in.
// flies 0: loaded, too high. flies < 0: no Crane Fly is loaded.
void holdGrass(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const int flies)
{
    const bool party = PChar->PParty != nullptr && PChar->PParty->members.size() > 1;
    // Any non-zero count, including a positive one, is the no-source line. Callers pass <= 0.
    if (flies == 0)
    {
        askGrass(bot, tick, 0, party, true, true, false);
        return;
    }
    ShowInfoFmt("bots: {} job quest stopped: no source for item {}", bot.name, kGausebitWildgrass);
    noteGrassHour(bot, tick);
}

// The licence ask while a real player is in the party. jobNext is every other unlock, so this hour is not that clock.
auto grassAsks() -> std::map<uint32, timer::time_point>&
{
    static std::map<uint32, timer::time_point> at;
    return at;
}

auto grassAskAt(const uint32 id) -> timer::time_point&
{
    return grassAsks()[id];
}

void eraseGrassAsk(const uint32 id)
{
    grassAsks().erase(id);
}

// Holds the nation runner for one check gap while the farm is up. A job trip left in the slot is cleared
// without dropFocus, which would zero the farm item. A nation walk or a limit break is not this trip.
void releaseGrassTrip(Bot& bot, const timer::time_point tick)
{
    if (bot.mission && bot.mission->job)
    {
        endQuietWalk(bot.charId, arbiter::PlanKind::Mission);
        bot.mission.reset();
    }
    if (bot.missionNext < tick + checkGap())
    {
        bot.missionNext = tick + checkGap();
    }
}

// The one end. The marker is what makes this the wounds farm, even if farmItem was already cleared.
void stopGrassFarm(Bot& bot, const timer::time_point tick, const char* reason)
{
    if (!bot.woundsFarm)
    {
        return;
    }
    endWoundsFarm(bot, tick, reason);
}

// Chocobo's Wounds, prog 1 through 6, still short one clump. The feed rows are the only step that farms it.
auto woundsNeedsGrass(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || charutils::getQuestStatus(PChar, 3, 4) != 1)
    {
        return false;
    }
    const auto prog = PChar->getCharVar("Quest[3][4]Prog");
    return prog >= 1 && prog <= 6 && inventoryCount(PChar, kGausebitWildgrass) < 1;
}

// The wounds farm, not a craft hunt that happens to roll the same item. The marker is the session flag.
auto woundsGrassFarm(const Bot& bot, CCharEntity* PChar) -> bool
{
    return PChar != nullptr && bot.woundsFarm && bot.activity == Activity::Farm;
}

// Engaged with, or targeting, the trip's mob. A member joining must not drop that fight.
// The mob is mission->mobId. Job kills and leeches write it when they choose a target.
// A camp hunt's focus is some other prey and does not keep the trip.
auto tripMobFight(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || !bot.mission)
    {
        return false;
    }
    const uint32 mob = bot.mission->mobId;
    if (mob == 0)
    {
        return false;
    }
    if (bot.focusTarget == mob)
    {
        return true;
    }
    const auto* battle = PChar->GetBattleTarget();
    return battle != nullptr && battle->id == mob;
}

// Members PopMember takes off the vector while they cross a zone line, or who are on another map. Their
// accounts_parties row still carries this party id. A result that is larger than the vector is kept for
// two seconds. A short result is not reused: a mate can join and zone before the next tick sees both.
struct PartyAway
{
    uint32 size{};
    bool   cohort[5]{};
};

auto partyAway(const CCharEntity* PChar, const timer::time_point tick) -> PartyAway
{
    PartyAway none;
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return none;
    }
    none.size = static_cast<uint32>(PChar->PParty->members.size());
    struct Cached
    {
        timer::time_point at{};
        PartyAway         roll{};
    };
    static std::map<uint32, Cached> seen;
    const auto partyId = PChar->PParty->GetPartyID();
    // The vector grew. A cached size of one must not be what the next zone-out reads.
    if (none.size >= 2 || partyId == 0)
    {
        if (partyId != 0)
        {
            seen.erase(partyId);
        }
        if (seen.size() > 2048)
        {
            std::erase_if(seen, [&](const auto& one) { return tick - one.second.at > std::chrono::minutes(5); });
        }
        return none;
    }
    auto& row = seen[partyId];
    if (row.at != timer::time_point{} && tick >= row.at && tick - row.at < std::chrono::seconds(2) && row.roll.size > none.size)
    {
        return row.roll;
    }
    row.at        = tick;
    row.roll      = PartyAway{};
    row.roll.size = none.size;
    std::set<uint32> listed;
        for (const auto* member : PChar->PParty->members)
        {
            if (member != nullptr)
            {
                listed.insert(member->id);
            }
        }
        const auto rset = ([&]
        {
            BotDbTimer t;
            return db::preparedStmt("SELECT charid FROM accounts_parties WHERE partyid = ?", partyId);
        }());
        if (rset)
        {
            uint32 n = 0;
            while (rset->next())
            {
                const auto id = rset->get<uint32>("charid");
                if (id == 0)
                {
                    continue;
                }
                ++n;
                if (listed.contains(id))
                {
                    continue;
                }
                const auto side = poolCohort(id);
                if (side < 5)
                {
                    row.roll.cohort[side] = true;
                }
            }
            row.roll.size = n;
        }
    if (seen.size() > 2048)
    {
        std::erase_if(seen, [&](const auto& one) { return tick - one.second.at > std::chrono::minutes(5); });
    }
    return row.roll;
}

// Keystone, Yamato, or Famiglia, with a same-side mate listed or still in the party while they zone.
// Vanadiel's Harem is cohort 4 and is not an endgame bot: a Harem camp party is a camp party.
auto cohortPartyNow(const Bot& leaderBot, const CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!endgameBot(leaderBot) || PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    if (holdsCohortParty(leaderBot, PChar))
    {
        return true;
    }
    if (PChar->PParty->members.size() >= 2)
    {
        return false;
    }
    const auto side = botCohort(leaderBot);
    if (side == 0 || side >= 5)
    {
        return false;
    }
    return partyAway(PChar, tick).cohort[side];
}

// The party is walking or standing at this trip's circle together. A personal step that merely names a circle,
// while the party is camped somewhere else, is not.
auto partyAtTripCircle(const Bot& bot, const CCharEntity* PChar, const bool others) -> bool
{
    if (!others || !bot.mission || PChar == nullptr || PChar->loc.zone == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto* circle = circleOfTrip(*bot.mission);
    if (circle == nullptr)
    {
        return false;
    }
    const bool  zone     = static_cast<uint16>(PChar->getZone()) == circle->zone;
    const float door     = zone ? distance(PChar->loc.p, spotAt(circle->ex, circle->ey, circle->ez)) : 0.0f;
    const bool  standing = partyready::atCircle(zone, PChar->PBattlefield != nullptr, door);
    const bool  campPull = hasPull(PChar) && !pullMadeOnTrip(PChar);
    // In the circle's zone with the party, or at its door. A camp pull that is not the door is a camp.
    // A trip that only names the circle, while the party is still in town, is not this.
    if (!zone || (campPull && !standing))
    {
        return false;
    }
    if (PChar->PParty->members.size() < 2)
    {
        return true; // the other member is in transit or on another map; `others` already required that
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member == nullptr || member == PChar)
        {
            continue;
        }
        if (member->loc.zone == nullptr || member->status == xi::Status::Disappear)
        {
            return true;
        }
        if (static_cast<uint16>(member->getZone()) == circle->zone)
        {
            return true;
        }
    }
    return false;
}

// LB2 in the old-school mountains, or Beyond Infinity. followLimitParty walks the members; the leader keeps the trip.
auto limitPartyFightNow(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (!bot.mission || !bot.mission->lb || PChar == nullptr)
    {
        return false;
    }
    const auto here = PChar->loc.zone != nullptr ? static_cast<uint16>(PChar->getZone()) : static_cast<uint16>(0);
    const auto trip = static_cast<uint16>(bot.mission->zone);
    const bool oldSchool = settings::get<bool>("main.OLDSCHOOL_G2");
    const bool mountains = oldSchool && bot.lbActive == 2 && (here == 112 || trip == 112);
    const bool infinity  = bot.lbActive == 10 && (here == 139 || trip == 139);
    return mountains || infinity;
}

// MISSION_TURNIN_FIRST (bot_turnin_first.h). True when the licence / job-unlock runner should start nothing this tick
// because the current nation step is a turn-in this bot already holds and onMission, later in think, can take it now
// (a nation trip is set, or the mission backoff is over or only a start delay). A party, camp or real-player hold is no
// yield. At most 20 min of yielding per (bot, step) unless the nation trip is still moving, then one give-up line.
// Off: false without reading anything. Main thread only.
auto turninFirstBook() -> turninfirst::Book&
{
    static turninfirst::Book book;
    return book;
}

static_assert(static_cast<std::int64_t>(kPoolStartSpread) * 1000 <= turninfirst::kStartDelayMs);

// onMission holds the nation trip for a party, a camp or a real player. The runners' own party returns apply then.
auto turninHeld(const Bot& bot, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool campLeaderHold) -> bool
{
    if (withRealPlayer || bot.withPlayer || campLeaderHold || recruitByLeader(bot.charId) != nullptr)
    {
        return true;
    }
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    // A pool bot in a party starts no licence or job walk anyway. A cohort walks its missions together.
    if (!endgameBot(bot))
    {
        return PChar->PParty->members.size() > 1 || partyAway(PChar, tick).size > 1;
    }
    const auto view = leaderHoldView(bot, PChar, withRealPlayer, tick);
    return view.hold || view.memberHeld;
}

auto turninFirst(const Bot& bot, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool campLeaderHold) -> bool
{
    if (!missionTurninFirstOn() || PChar == nullptr || PChar->loc.zone == nullptr || !missionsOn())
    {
        return false;
    }
    const bool typed  = bot.mission && (bot.mission->job || bot.mission->subjob || bot.mission->lb || bot.mission->af);
    const auto nation = nationId(PChar);
    turninfirst::Look look;
    look.on          = true;
    look.nationRuns  = goalMissionRuns(bot);
    look.errandBot   = !bot.citizen && (endgameBot(bot) || poolErrandBot(bot));
    look.ownRunning  = bot.woundsFarm || typed;
    look.tripSet     = bot.mission.has_value() && !typed;
    const auto nowMs = msOf(tick);
    look.backoffOver = turninfirst::nationSoon(nowMs, msOf(bot.missionNext), msOf(bot.missionFailUntil));
    if (!look.nationRuns || !look.errandBot || look.ownRunning || (!look.tripSet && !look.backoffOver) || nation > 2)
    {
        return false;
    }
    const auto* fact = nextFact(PChar, nation);
    if (fact == nullptr)
    {
        return false;
    }
    look.turninStep = fact->nItems > 0 && fact->fork == 0 && (fact->kind == ms::Kind::GuardTrade || fact->kind == ms::Kind::Npc);
    look.holding    = look.turninStep && holding(PChar, *fact);
    look.held       = look.holding && turninHeld(bot, PChar, withRealPlayer, tick, campLeaderHold);
    if (!turninfirst::yields(look))
    {
        return false;
    }
    const turninfirst::Spot at{ look.tripSet, static_cast<std::uint16_t>(PChar->getZone()), PChar->loc.p.x, PChar->loc.p.z };
    switch (turninfirst::clock(turninFirstBook(), bot.charId, factIndex(fact), nowMs, at))
    {
        case turninfirst::Verdict::YieldFirst:
            ShowInfoFmt("bots: {} turns in {} first ({}; the licence and job quests wait)", bot.name, fact->items[0],
                        fact->name != nullptr ? fact->name : "nation step");
            return true;
        case turninfirst::Verdict::Yield:
            return true;
        case turninfirst::Verdict::GiveUp:
            ShowInfoFmt("bots: {} turn-in first gave up after 20 min ({})", bot.name, fact->items[0]);
            return false;
        case turninfirst::Verdict::No:
            return false;
    }
    return false;
}

auto jobUnlock(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool licenceOnly, const bool campLeaderHold) -> bool
{
    if (bot.mission && bot.mission->subjob)
    {
        // The subjob trip is already in the slot, so the farm cannot zone. End the farm and let that quest run.
        if (bot.woundsFarm)
        {
            stopGrassFarm(bot, tick, "subjob");
        }
        return false;
    }
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    // MISSION_TURNIN_FIRST: a held nation turn-in goes first; a grass farm or job trip already running is not this.
    if (turninFirst(bot, PChar, withRealPlayer, tick, campLeaderHold))
    {
        return false;
    }
    if (!licenceOnly && !playerJobsOn() && !jobUnlocksExOn())
    {
        return false;
    }
    const bool cohort  = endgameBot(bot);
    const bool pool    = poolErrandBot(bot);
    // Beastmaster on a pool card. Same gate as the other pool unlocks. Endgame bots use the plan scan.
    const bool poolBst = pool && cardJobOf(bot) == static_cast<uint8>(xi::Job::BST);
    // Classic unlocks need PLAYER_JOBS. Expansion unlocks need JOB_UNLOCKS_EX. Either admits the bot.
    const bool classicWalk = playerJobsOn() && (cohort || pool);
    const bool exWalk      = jobUnlocksExOn() && (cohort || pool);
    if (!licenceOnly && ((!classicWalk && !exWalk) || bot.citizen || bot.hourglass || bot.bag))
    {
        if (bot.mission && bot.mission->job)
        {
            dropTrip(bot);
        }
        return false;
    }
    // Outside the meeting zone a solo cohort member walks home first. The job trip stays set.
    if (cohortMeetFirst(bot, PChar) && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
    {
        return false;
    }
    // A camp party with members already in: do not start or walk a job trip this tick. onMission sets it aside and
    // logs the hold. A cutscene, a battlefield, or a fight with this trip's mob keeps the trip. A shared circle,
    // a limit-break party fight, and a cohort on its mission are not campLeaderHold.
    // The grass farm owns this tick (it is not a trip to set aside).
    if (!bot.woundsFarm && PChar->PBattlefield == nullptr && !PChar->isInEvent() && PChar->status != xi::Status::Disappear &&
        !PChar->requestedZoneChange && !tripMobFight(bot, PChar) && campLeaderHold)
    {
        return false;
    }
    // Still recruiting. The trip stays set and does not walk while invitees are on the way.
    if (recruitByLeader(bot.charId) != nullptr && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
    {
        return false;
    }
    timer::time_point spreadJob{};
    if (pool && !(bot.mission && bot.mission->job) && poolStagger(bot, tick))
    {
        spreadJob = bot.jobNext;
    }
    if (withRealPlayer)
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        // The walk stays with the player. A grass farm would leave them. jobNext is every unlock,
        // so a licence ask uses its own hour and is skipped when this bot is not after the licence.
        if (woundsGrassFarm(bot, PChar))
        {
            stopGrassFarm(bot, tick, "party");
        }
        if (!chocoboWanted(PChar->id) || !woundsNeedsGrass(PChar))
        {
            return false;
        }
        auto& asked = grassAskAt(PChar->id);
        if (tick < asked)
        {
            return false;
        }
        asked = tick + std::chrono::hours(1);
        const bool party = PChar->PParty != nullptr && PChar->PParty->members.size() > 1;
        askGrass(bot, tick, gausebitFlies(PChar), party, false, true, false);
        return false;
    }
    if (PChar->isInEvent())
    {
        return bot.mission && bot.mission->job;
    }
    if (!usable(PChar))
    {
        return false;
    }
    // A pool bot in a pool party plays with the party. A job trip used to start from inside one and stand in
    // Upper Jeuno for Chocobo's Wounds, and the leader held the whole party at the meet for hours waiting on it.
    // The quest's own progress is on the character, so the trip picks up again once the party is over.
    if (pool && !cohort && !bot.woundsFarm && PChar->PParty != nullptr && PChar->PParty->members.size() > 1 && PChar->status != xi::Status::Disappear &&
        !PChar->requestedZoneChange)
    {
        if (bot.mission && bot.mission->job)
        {
            ShowInfoFmt("bots: {} sets the job quest aside for the party", bot.name);
            dropTrip(bot);
        }
        if (bot.jobNext < tick + checkGap())
        {
            bot.jobNext = tick + checkGap();
        }
        return false;
    }

    if (!licenceOnly && bot.jobWant != 0 && jobOpen(PChar, bot.jobWant))
    {
        if (bot.jobWant == static_cast<uint8>(xi::Job::BST))
        {
            ShowInfoFmt("bots: {} unlocks BST", bot.name);
        }
        ShowInfoFmt("bots: {} unlocked {}", bot.name, jobName(bot.jobWant));
        if (bot.mission && bot.mission->job)
        {
            dropTrip(bot);
        }
        bot.jobWant  = 0;
        bot.jobNoted = 0;
        // The stagger just set this. Clearing it used to skip the login spread on the same tick.
        if (spreadJob == timer::time_point{})
        {
            bot.jobNext = {};
        }
    }
    // A nation trip started after a stop must not clear this wait. Only an open job trip continues.
    // The old test was !bot.mission, so a mission the stop had just handed back was paused again
    // on the next tick. Expansion unlocks and the beastmaster card use this wait. The licence walk
    // does not: that hour is its own clock, so a missing quest does not stall the feeds.
    // Solo, the farm is the step. A job trip would make travel() refuse the walk to the flies.
    // A real player's party already returned. A cohort party is not left, so the farm stops.
    const bool grassFarm = woundsGrassFarm(bot, PChar);
    if (grassFarm && holdsCohortParty(bot, PChar))
    {
        stopGrassFarm(bot, tick, "party");
        if (PChar->PParty != nullptr && PChar->PParty->members.size() > 1)
        {
            askGrass(bot, tick, gausebitFlies(PChar), true, false, false, true);
        }
        // A party stop does not arm the hour on its own. This wait is the ask.
        noteGrassHour(bot, tick);
        if (bot.mission && bot.mission->job)
        {
            dropTrip(bot);
        }
        return false;
    }
    // A nation walk or a limit break in the slot blocks travel(). Stop the farm so that trip can run,
    // and so dropTrip cannot zero the farm item out from under a hunt that is still marked.
    if (grassFarm && bot.mission && !bot.mission->job)
    {
        stopGrassFarm(bot, tick, "mission");
        return false;
    }
    if (grassFarm)
    {
        if (tick >= bot.activityUntil)
        {
            stopGrassFarm(bot, tick, "time");
        }
        else
        {
            releaseGrassTrip(bot, tick);
            return false;
        }
    }
    if (!licenceOnly && !(bot.mission && bot.mission->job) && tick < bot.jobNext)
    {
        return false;
    }

    // JOBQUEST_NOPATH_FIX: an unlock whose route needed a pass this bot lacks waits out its 6 h park. Off: never parked.
    const bool nopathFix = !licenceOnly && jobquestNopathFixOn();
    const auto parked    = [&](const uint8 id) -> bool {
        return nopathFix && jobUnlockParked(bot, id, tick, nullptr) != timer::time_point{};
    };
    const auto jobAllowed = [&](const uint8 id) -> bool {
        if (id < 7 || id >= MAX_JOBTYPE || static_cast<xi::Job>(id) == xi::Job::MON || jobOpen(PChar, id) || parked(id))
        {
            return false;
        }
        // Expansion jobs stay visible with the switch off, so rowsFor can still log "no unlock quest yet".
        if (id >= 16)
        {
            return true;
        }
        return playerJobsOn() && endgameBot(bot);
    };
    uint8 job = 0;
    if (licenceOnly)
    {
        job = kBstJob;
    }
    // One beastmaster path: the card, when this bot is not already earning a different unlock.
    // A pool jobWant of beastmaster does not start it. The unlock itself is PLAYER_JOBS.
    else if (poolBst && playerJobsOn() && !jobOpen(PChar, kBstJob) && (bot.jobWant == 0 || bot.jobWant == kBstJob) && !parked(kBstJob))
    {
        job = kBstJob;
    }
    else if (bot.jobWant != 0 && !jobOpen(PChar, bot.jobWant) && !(pool && !cohort && bot.jobWant == kBstJob) && !parked(bot.jobWant))
    {
        // Expansion jobs stay selectable with the switch off, so rowsFor can log "no unlock quest yet".
        // Classic jobs need PLAYER_JOBS. A different jobWant is not pulled onto the BST card.
        const bool expansion = bot.jobWant >= 16 && bot.jobWant < MAX_JOBTYPE;
        const bool classic   = bot.jobWant >= 7 && bot.jobWant <= 15 && playerJobsOn();
        if (expansion || classic)
        {
            job = bot.jobWant;
        }
    }
    // Endgame scans the plan. A pool bot scans only while JOB_UNLOCKS_EX is on, and jobAllowed
    // still refuses PLD-SMN there, so that scan cannot start a classic unlock or beastmaster.
    if (job == 0 && (cohort || (pool && jobUnlocksExOn())))
    {
        const uint8 home = bot.plan.home != 0 ? bot.plan.home : bot.job;
        const uint8 ids[] = { home, bot.plan.support, bot.plan.extra[0], bot.plan.extra[1] };
        for (const auto id : ids)
        {
            if (jobAllowed(id))
            {
                job = id;
                break;
            }
        }
    }
    if (job == 0)
    {
        if (bot.mission && bot.mission->job)
        {
            dropTrip(bot);
        }
        return false;
    }
    if (!licenceOnly)
    {
        bot.jobWant = job;
    }
    if (!licenceOnly && job >= 16 && job <= 22 && jobUnlocksExOn() && !expansionOpen(job))
    {
        if (bot.jobNoted != job)
        {
            ShowInfoFmt("bots: {} {} blocked ({})", bot.name, jobName(job), expansionBlockReason(job));
            bot.jobNoted = job;
        }
        bot.jobNext = tick + std::chrono::hours(1);
        if (bot.mission && bot.mission->job)
        {
            dropTrip(bot);
        }
        return false;
    }
    if (!licenceOnly && !rowsFor(job))
    {
        if (bot.jobNoted != job)
        {
            ShowInfoFmt("bots: {} job {} has no unlock quest yet", bot.name, jobName(job));
            bot.jobNoted = job;
        }
        bot.jobNext = tick + std::chrono::hours(1);
        if (bot.mission && bot.mission->job)
        {
            dropTrip(bot);
        }
        return false;
    }

    if (job == kBstJob && keepWoundsStatus(PChar, tick))
    {
        holdWoundsTrip(bot, PChar, tick, licenceOnly);
        return false;
    }

    const ju::Step* step  = nullptr;
    std::size_t     at    = 0;
    int             which = 0; // 0 base, 1 door, 2 expansion quest
    if (job >= 16 && jobUnlocksExOn() && !doorOpen(PChar, job))
    {
        const auto group = doorGroup(job);
        for (std::size_t i = 0; i < std::size(jx::kDoors); ++i)
        {
            if (jx::kDoors[i].job != group || !stepReady(PChar, jx::kDoors[i]))
            {
                continue;
            }
            step  = &jx::kDoors[i];
            at    = i;
            which = 1;
            break;
        }
    }
    if (step == nullptr && job >= 16 && jobUnlocksExOn() && expansionOpen(job) && doorOpen(PChar, job))
    {
        for (std::size_t i = 0; i < std::size(jx::kSteps); ++i)
        {
            if (jx::kSteps[i].job != job || !stepReady(PChar, jx::kSteps[i]))
            {
                continue;
            }
            step  = &jx::kSteps[i];
            at    = i;
            which = 2;
            break;
        }
    }
    if (step == nullptr && job <= 15)
    {
        for (std::size_t i = 0; i < std::size(ju::kSteps); ++i)
        {
            if (ju::kSteps[i].job != job || !stepReady(PChar, ju::kSteps[i]))
            {
                continue;
            }
            if (licenceOnly && (ju::kSteps[i].quest != 4 || ju::kSteps[i].name == nullptr || std::string_view(ju::kSteps[i].name).find("wounds") != 0))
            {
                continue;
            }
            step = &ju::kSteps[i];
            at   = i;
            break;
        }
    }
    if (step == nullptr)
    {
        if (licenceOnly && charutils::getQuestStatus(PChar, 3, 4) == 1 && woundsWaiting(PChar->getCharVar("Quest[3][4]Timer")))
        {
            return true;
        }
        if (bot.mission && bot.mission->job)
        {
            dropTrip(bot);
        }
        if (bot.jobNext < tick + checkGap())
        {
            bot.jobNext = tick + checkGap();
        }
        return false;
    }

    // An open limit break owns this trip. Taking it over retargets every tick and neither walk finishes.
    if (bot.mission && bot.mission->lb)
    {
        return false;
    }
    if (const auto room = rewardRoom(*step); room > 0)
    {
        auto*      bag  = PChar->getStorage(xi::Container::Inventory);
        const auto free = bag != nullptr ? static_cast<int>(bag->GetFreeSlotsCount()) : 0;
        if (free < room)
        {
            if (bot.jobNoted != job)
            {
                ShowInfoFmt("bots: {} {} blocked (needs {} free inventory slot{})", bot.name, jobName(job), room, room == 1 ? "" : "s");
                bot.jobNoted = job;
            }
            bot.jobNext = tick + std::chrono::hours(1);
            if (bot.mission && bot.mission->job)
            {
                dropTrip(bot);
            }
            return false;
        }
    }

    uint16 needItem = 0;
    uint16 needQty  = 0;
    if (sameStep(step->name, "door road trade"))
    {
        for (const auto id : kRoadBeginner)
        {
            if (inventoryCount(PChar, id) < 1)
            {
                needItem = id;
                needQty  = 1;
                break;
            }
        }
    }
    if (needItem == 0 && step->hold != 0 && inventoryCount(PChar, step->hold) < 1)
    {
        needItem = step->hold;
        needQty  = 1;
    }
    else if (step->item0 != 0 && step->n0 > 0 && inventoryCount(PChar, step->item0) < step->n0)
    {
        needItem = step->item0;
        needQty  = step->n0;
    }
    else if (step->item1 != 0 && step->n1 > 0 && inventoryCount(PChar, step->item1) < step->n1)
    {
        needItem = step->item1;
        needQty  = step->n1;
    }

    // No vendor, craft, gather, fish, or loaded drop. Pausing the nation walk first dropped it, the
    // mission runner started another, and the hour on jobNext was skipped because a trip was set.
    // There is no job trip yet, so this return does not drop one. The hour is what the next pass reads,
    // including the licence walk.
    // Gausebit is a Crane Fly drop. The farm is the fetch, and its stop clears the want so the
    // activity roll does not hunt 534 again. A bot under the flies waits the same hour, or asks the party.
    // A full bag, a real player's party, or the gap after a farm starts nothing, so a nation walk stays.
    const bool grass    = needItem == kGausebitWildgrass;
    const bool grassOn  = grass && bot.woundsFarm;
    const bool busyItem = bot.shop || bot.gather || bot.crafting || bot.fishing;
    const bool otherWant = !grass && (bot.wantItem == needItem || bot.wantedItem == needItem);
    if (needItem != 0 && !busyItem && !grassOn && !otherWant)
    {
        // A zone change in progress keeps the trip: dropTrip would cut the route on the way through.
        if ((PChar->status == xi::Status::Disappear || PChar->requestedZoneChange) && bot.mission && bot.mission->job)
        {
            return true;
        }
        // An open job trip reaches the fetch below, which scans the same tables. Doing it
        // here as well walks them twice on every tick the vendor is closed.
        if (!(bot.mission && bot.mission->job))
        {
            if (grass)
            {
                if (const auto flies = gausebitFlies(PChar); flies <= 0)
                {
                    holdGrass(bot, PChar, tick, flies);
                    return false;
                }
                // These start nothing. Checked after the nation-walk pause, they dropped that walk and then waited.
                // The ask is the licence only, on its own hour. jobNext would block every other unlock.
                if (bot.withPlayer && PChar->PParty != nullptr)
                {
                    if (chocoboWanted(PChar->id) && PChar->PParty->members.size() > 1)
                    {
                        auto& asked = grassAskAt(PChar->id);
                        if (tick >= asked)
                        {
                            askGrass(bot, tick, 1, true, false, false, false);
                            asked = tick + std::chrono::hours(1);
                        }
                    }
                    return false;
                }
                // Before the nation-walk pause. A cohort party is not left, and that walk stays.
                if (holdsCohortParty(bot, PChar))
                {
                    if (PChar->PParty != nullptr && PChar->PParty->members.size() > 1)
                    {
                        askGrass(bot, tick, 1, true, false, false, false);
                    }
                    noteGrassHour(bot, tick);
                    return false;
                }
                if (bagNearlyFull(PChar))
                {
                    noteGrassHour(bot, tick);
                    return false;
                }
                if (tick < bot.nextActivity)
                {
                    if (bot.jobNext < bot.nextActivity)
                    {
                        bot.jobNext = bot.nextActivity;
                    }
                    return false;
                }
            }
            else if (!itemHasPlayerSource(PChar, needItem))
            {
                ShowInfoFmt("bots: {} job quest stopped: no source for item {}", bot.name, needItem);
                bot.jobNext = tick + std::chrono::hours(1);
                return false;
            }
        }
    }

    // The early block already asked. This is the case it did not run (a shop, a gather) so the pause
    // below cannot drop the nation walk and then only wait.
    if (grass && !grassOn && holdsCohortParty(bot, PChar) && !(bot.mission && bot.mission->job))
    {
        return false;
    }

    if (bot.mission && bot.mission->af)
    {
        return false;
    }
    if (bot.mission && !bot.mission->job)
    {
        const bool field = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Battlefield);
        const bool plain = bot.mission->act == MissionAct::Walk && !fighting(PChar) && !field;
        if (!plain)
        {
            return false;
        }
        ShowInfoFmt("bots: {} pauses a mission walk for a job quest", bot.name);
        dropTrip(bot);
    }

    if (needItem != 0 && holdsCohortParty(bot, PChar))
    {
        // Fetching the item used to leave the party. A job trip left set also blocks follow's zone move.
        // A zone change in progress keeps the trip: dropTrip would cut the route on the way through.
        const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
        if (zoning && bot.mission && bot.mission->job)
        {
            return true;
        }
        // The grass farm only runs alone. A cohort party stays together. The flies, if this bot
        // can take them, are asked for. A bot under them uses the same hour as no source.
        if (grass && !grassOn && !busyItem)
        {
            const auto flies = gausebitFlies(PChar);
            if (flies <= 0)
            {
                holdGrass(bot, PChar, tick, flies);
            }
            else if (PChar->PParty != nullptr && PChar->PParty->members.size() > 1)
            {
                askGrass(bot, tick, flies, true, true, false, false);
            }
            else
            {
                noteGrassHour(bot, tick);
            }
            if (bot.mission && bot.mission->job)
            {
                dropTrip(bot);
            }
            return false;
        }
        if (bot.mission && bot.mission->job)
        {
            dropTrip(bot);
        }
        if (bot.jobNext < tick + checkGap())
        {
            bot.jobNext = tick + checkGap();
        }
        return false;
    }

    if (!bot.mission)
    {
        bot.mission = MissionTrip{};
    }
    bot.mission->job       = true;
    bot.mission->subjob    = false;
    if (jobquestNopathFixOn())
    {
        // The unlock a no-path stop of this trip would park. The licence walk parks nothing.
        jobNopathBook().bots[bot.charId].job = licenceOnly ? static_cast<uint8>(0) : job;
    }
    bot.mission->lb        = false;
    bot.mission->af        = false;
    bot.mission->jobWin    = (step->flags & ju::kWin) != 0 ? step->arg : 0;
    bot.mission->jobUpdate = (step->flags & ju::kUpdate) != 0;

    if (needItem != 0)
    {
        if (busyItem || grassOn || otherWant)
        {
            return false;
        }
        if (grass)
        {
            const auto flies = gausebitFlies(PChar);
            if (flies <= 0)
            {
                holdGrass(bot, PChar, tick, flies);
                dropTrip(bot);
                return false;
            }
            // A real player's party is not left. The farm runner only hunts while this bot is alone.
            // The ask is the licence only. jobNext would block every other unlock after the player leaves.
            if (bot.withPlayer && PChar->PParty != nullptr)
            {
                if (chocoboWanted(PChar->id) && PChar->PParty->members.size() > 1)
                {
                    auto& asked = grassAskAt(PChar->id);
                    if (tick >= asked)
                    {
                        askGrass(bot, tick, 1, true, false, false, false);
                        asked = tick + std::chrono::hours(1);
                    }
                }
                dropTrip(bot);
                return false;
            }
            // The farm that just stopped waits out its gap. Starting it again on this tick reprints the line.
            if (tick < bot.nextActivity)
            {
                if (bot.jobNext < bot.nextActivity)
                {
                    bot.jobNext = bot.nextActivity;
                }
                dropTrip(bot);
                return false;
            }
            // A full bag stops the farm on the same tick. Wait the hour instead of leaving the party to reprint it.
            if (bagNearlyFull(PChar))
            {
                noteGrassHour(bot, tick);
                dropTrip(bot);
                return false;
            }
            // A formed cohort party already waited above. Any other party, including one still recruiting, leaves first.
            if (PChar->PParty != nullptr && !holdsCohortParty(bot, PChar))
            {
                leaveParty(bot, packets);
            }
            if (!startGausebitFarm(bot, PChar, gausebitGoal(*step), tick))
            {
                noteGrassHour(bot, tick);
                dropTrip(bot);
            }
            else
            {
                // startGausebitFarm already cleared the job trip so the farm can zone. missionNext
                // holds a new nation walk until the farm stops. The marker keeps a limit break from starting.
                releaseGrassTrip(bot, tick);
            }
            return false;
        }
        // A formed cohort party already waited above. Any other party, including one still recruiting, leaves first.
        if (PChar->PParty != nullptr && !holdsCohortParty(bot, PChar))
        {
            leaveParty(bot, packets);
        }
        const auto took = seekPlayerItem(bot, packets, PChar, needItem, needQty, tick);
        if (took < 0)
        {
            ShowInfoFmt("bots: {} job quest stopped: no source for item {}", bot.name, needItem);
            bot.jobNext = tick + std::chrono::hours(1);
            dropTrip(bot);
        }
        return false;
    }

    const ms::Fact& stepFact = which == 1 ? doorFactRows()[at] : which == 2 ? exFactRows()[at] : jobFactRows()[at];
    const auto      index = (step->flags & ju::kRainbow) != 0 ? static_cast<uint16>(900)
                            : which == 1                      ? static_cast<uint16>(kDoorFactBase + at)
                            : which == 2                      ? static_cast<uint16>(kExFactBase + at)
                                                              : static_cast<uint16>(1000 + at);
    const bool named = (step->flags & (ju::kKills | ju::kSaber | ju::kLeech | ju::kRainbow)) != 0;
    if (!named && fighting(PChar) && step->kind != ms::Kind::Nm && step->kind != ms::Kind::Bcnm)
    {
        return false;
    }
    if (bot.mission->fact != index)
    {
        ShowInfoFmt("bots: {} job quest {}", bot.name, step->name);
        bot.mission->jobSeq     = 0;
        bot.mission->acted      = false;
        bot.mission->looked     = false;
        bot.mission->registered = false;
        bot.mission->actedAt    = {};
        bot.mission->jobUpdated = false;
        bot.mission->talkTries  = 0;
        bot.mission->defaultRetalks = 0;
        bot.mission->hopLeg     = nullptr;
        if (which == 1)
        {
            const auto group = doorGroup(job);
            const auto bit   = static_cast<uint8>(group == 16 ? 1 : group == 19 ? 2 : 4);
            if ((bot.jobDoor & bit) == 0)
            {
                const char* chain = group == 16 ? "the Road to Aht Urhgan" : group == 19 ? "Cavernous Maws" : "Adoulin entry";
                ShowInfoFmt("bots: {} starts {}", bot.name, chain);
                bot.jobDoor = static_cast<uint8>(bot.jobDoor | bit);
            }
        }
    }
    bot.mission->jobQuiz = (step->flags & ju::kQuiz) != 0;
    if (step->job >= 16)
    {
        const auto hop = ensureReach(bot, packets, PChar, tick, *step, index);
        if (hop == Hop::Busy)
        {
            return true;
        }
        if (hop == Hop::Yield)
        {
            return false;
        }
        // The crossing used this step's index. Drop its talk before the step's own NPC.
        if (bot.mission->hopLeg != nullptr)
        {
            bot.mission->hopLeg         = nullptr;
            bot.mission->acted          = false;
            bot.mission->actedAt        = {};
            bot.mission->talkTries      = 0;
            bot.mission->defaultRetalks = 0;
            bot.mission->looked         = false;
            bot.mission->talkWaitLogged = false;
        }
        const auto special = walkSpecial(bot, packets, PChar, tick, *step, index);
        if (special == Hop::Busy)
        {
            return true;
        }
        if (special == Hop::Yield)
        {
            return false;
        }
    }

    if ((step->flags & ju::kKills) != 0)
    {
        bot.mission->fact = index;
        if (!wearMain(bot, packets, PChar, step->item0))
        {
            return true;
        }
        if (PChar->getZone() != static_cast<xi::ZoneId>(step->zone))
        {
            dropFocus(bot);
            goTo(bot, packets, PChar, tick, step->zone, spotAt(step->x, step->y, step->z), 30.0f);
            return true;
        }
        if (auto* held = dynamic_cast<CMobEntity*>(PChar->GetEntity(static_cast<uint16>(bot.focusTarget & 0xFFF), TYPE_MOB));
            held != nullptr && held->id == bot.focusTarget && !held->isDead() && held->PAI != nullptr && held->PAI->IsSpawned() &&
            realPlayerAt(static_cast<xi::ZoneId>(step->zone), held->loc.p, kPlayerGap) == nullptr)
        {
            bot.mission->mobId = held->id;
            return false;
        }
        dropFocus(bot);
        bot.mission->mobId = 0;
        CMobEntity* pick = nullptr;
        snapshotMobs(PChar->loc.zone, [&](CMobEntity* mob) {
            if (pick != nullptr || mob == nullptr || mob->isDead() || mob->PAI == nullptr || !mob->PAI->IsSpawned() || mob->m_Type != xi::MobType::Normal)
            {
                return;
            }
            if (distance(PChar->loc.p, mob->loc.p) > 50.0f || realPlayerAt(static_cast<xi::ZoneId>(step->zone), mob->loc.p, kPlayerGap) != nullptr)
            {
                return;
            }
            pick = mob;
        });
        if (pick == nullptr)
        {
            goTo(bot, packets, PChar, tick, step->zone, spotAt(step->x, step->y, step->z), 30.0f);
            return true;
        }
        bot.focusTarget    = pick->id;
        bot.mission->mobId = pick->id;
        return false;
    }

    if ((step->flags & ju::kSaber) != 0)
    {
        bot.mission->fact = index;
        dropFocus(bot);
        if (fighting(PChar))
        {
            disengage(bot, packets);
        }
        auto*      mob     = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(step->arg, TYPE_MOB));
        const bool spawned = mob != nullptr && mob->PAI != nullptr && mob->PAI->IsSpawned() && !mob->isDead();
        if (!spawned)
        {
            const std::vector<Peer> peers;
            return runFact(bot, packets, PChar, tick, stepFact, peers);
        }
        if (PChar->getZone() != mob->getZone() || distance(PChar->loc.p, mob->loc.p) > 28.0f)
        {
            goTo(bot, packets, PChar, tick, static_cast<uint16>(mob->getZone()), mob->loc.p, 20.0f);
        }
        return true;
    }

    if ((step->flags & ju::kLeech) != 0)
    {
        bot.mission->fact = index;
        const bool here  = PChar->getZone() == static_cast<xi::ZoneId>(step->zone);
        CMobEntity* live = nullptr;
        if (here)
        {
            for (uint32 i = 0; i < 3; ++i)
            {
                auto* mob = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(step->arg + i, TYPE_MOB));
                if (mob == nullptr || mob->getZone() != PChar->getZone() || mob->PAI == nullptr || !mob->PAI->IsSpawned() || mob->isDead())
                {
                    continue;
                }
                live = mob;
                break;
            }
        }
        // One living leech is the fight. None up: the same trigger either spawns them or takes the coral.
        if (here && live != nullptr)
        {
            if (realPlayerAt(static_cast<xi::ZoneId>(step->zone), live->loc.p, kPlayerGap) != nullptr)
            {
                dropFocus(bot);
                auto away = live->loc.p;
                away.x += 20.0f;
                goTo(bot, packets, PChar, tick, step->zone, away, kStand);
                return true;
            }
            if (distance(PChar->loc.p, live->loc.p) > 30.0f)
            {
                goTo(bot, packets, PChar, tick, step->zone, live->loc.p, 20.0f);
                return true;
            }
            bot.focusTarget    = live->id;
            bot.mission->mobId = live->id;
            return false;
        }
        dropFocus(bot);
        bot.mission->mobId = 0;
        const std::vector<Peer> peers;
        return runFact(bot, packets, PChar, tick, stepFact, peers);
    }

    if ((step->flags & ju::kRainbow) != 0)
    {
        const auto        light = static_cast<uint32>(charAt(PChar, "Quest[2][75]Light"));
        const ju::Rainbow* pick  = nullptr;
        for (const auto& row : ju::kRainbows)
        {
            auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(row.zone));
            const int bit = weatherBit(zone);
            if (bit >= 0 && (light & (1u << bit)) == 0)
            {
                pick = &row;
                break;
            }
        }
        if (pick == nullptr)
        {
            pick = &ju::kRainbows[0];
        }
        auto* fact = jobRainbow();
        if (fact->zone != pick->zone)
        {
            bot.mission->looked     = false;
            bot.mission->acted      = false;
            bot.mission->jobUpdated = false;
            bot.mission->expectCsid = pick->csid;
        }
        fact->zone = pick->zone;
        fact->csid = pick->csid;
        fact->x    = pick->x;
        fact->y    = pick->y;
        fact->z    = pick->z;
        bot.mission->jobUpdate = true;
        const std::vector<Peer> peers;
        return runFact(bot, packets, PChar, tick, *fact, peers);
    }

    const std::vector<Peer> peers;
    return runFact(bot, packets, PChar, tick, stepFact, peers);
}

// --- subjob quest. One of the two, never both. The NPC scripts write the log and call unlockJob(0). ---

auto subjobFacts() -> const std::vector<ms::Fact>&
{
    static const auto rows = []() {
        std::vector<ms::Fact> out;
        out.reserve(std::size(sq::kSteps));
        for (const auto& step : sq::kSteps)
        {
            ms::Fact fact{};
            fact.kind     = ms::Kind::Npc;
            fact.nation   = 255;
            fact.mission  = 255;
            fact.statusEq = 255;
            fact.option   = step.option;
            fact.csid     = step.csid;
            fact.zone     = step.zone;
            fact.npc      = step.npc;
            fact.x        = step.x;
            fact.y        = step.y;
            fact.z        = step.z;
            fact.name     = step.name;
            if (step.item != 0)
            {
                fact.items[0]  = step.item;
                fact.counts[0] = 1;
                fact.nItems    = 1;
            }
            out.push_back(fact);
        }
        return out;
    }();
    return rows;
}

auto questState(CCharEntity* PChar, const uint8 quest) -> uint8
{
    return charutils::getQuestStatus(PChar, sq::kLog, quest);
}

auto questProg(CCharEntity* PChar, const uint8 quest) -> int32
{
    const auto key = fmt::format("Quest[{}][{}]Prog", sq::kLog, quest);
    return charAt(PChar, key.c_str());
}

// 0 The Old Lady, 1 Elder Memories, -1 neither accepted or completed.
auto startedWhich(CCharEntity* PChar) -> int
{
    if (PChar == nullptr)
    {
        return -1;
    }
    if (questState(PChar, sq::kOldLady) >= sq::kAccepted)
    {
        return 0;
    }
    if (questState(PChar, sq::kElder) >= sq::kAccepted)
    {
        return 1;
    }
    return -1;
}

// Windurst is next to Mhaura. San d'Oria and Bastok are next to Selbina.
auto nearerWhich(const CCharEntity* PChar) -> int
{
    const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
    return nation == 2 ? 0 : 1;
}

auto chooseWhich(CCharEntity* PChar) -> int
{
    if (const auto own = startedWhich(PChar); own >= 0)
    {
        return own;
    }
    CCharEntity* nationFrom = PChar;
    int          party      = -1;
    if (PChar->PParty != nullptr)
    {
        if (auto* lead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader()); lead != nullptr)
        {
            nationFrom = lead;
        }
        for (auto* member : PChar->PParty->members)
        {
            auto* who = dynamic_cast<CCharEntity*>(member);
            if (who == nullptr || who == PChar)
            {
                continue;
            }
            if (const auto theirs = startedWhich(who); theirs >= 0)
            {
                party = theirs;
                break;
            }
        }
    }
    if (party >= 0)
    {
        const auto quest = party == 0 ? sq::kOldLady : sq::kElder;
        if (questState(PChar, quest) == sq::kAvailable)
        {
            return party;
        }
    }
    return nearerWhich(nationFrom);
}

auto supportUnlocked(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && (PChar->jobs.unlocked & 1u) != 0;
}

void releaseSubjobFarm(Bot& bot, const uint16 item)
{
    if (bot.woundsFarm && item == kGausebitWildgrass)
    {
        endWoundsFarm(bot, timer::now(), "subjob");
        bot.focusTarget = 0;
        return;
    }
    if (bot.wantedItem == item)
    {
        bot.wantedItem = 0;
    }
    if (bot.wantItem == item)
    {
        bot.wantItem = 0;
    }
    if (bot.activity == Activity::Farm && bot.farmItem == item)
    {
        noteFarmStopped(bot.charId, item, timer::now());
        bot.farmClockPending = false;
    }
    if (bot.farmItem == item)
    {
        bot.farmItem = 0;
        bot.farmGoal = 0;
    }
    if (bot.activity == Activity::Farm)
    {
        bot.activity      = Activity::None;
        bot.activityUntil = {};
        bot.activitySpot.reset();
        bot.farmClockPending = false;
    }
    bot.focusTarget = 0;
}

// The usual lot (wantsDrop) only runs when a real player is in the pool. A party of bots
// never answers, so the timeout hands a rare drop to whoever has not passed.
void lotSubjobItem(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint16 item)
{
    auto* pool = PChar->PTreasurePool;
    if (pool == nullptr || item == 0 || PChar->isInEvent() || PChar->isDead() || inventoryCount(PChar, item) >= 1)
    {
        return;
    }
    // Same yield as lotMission: a real player in the pool is a pass, not a lot, and not a silent slot.
    const bool yield = poolPlayer(PChar) != nullptr;
    if (yield && answeredLoot(PChar->id))
    {
        return;
    }
    // Only a slot the player hasn't answered yet is yielded. Once they pass (or it is about to expire),
    // the bot lots what it needs as usual.
    const auto yieldPass = [&](const uint8 slot)
    {
        if (!yield || !lootHeldForPlayer(PChar, slot))
        {
            return false;
        }
        passDrop(bot, packets, PChar, slot);
        return true;
    };
    const bool  party = PChar->PParty != nullptr && PChar->PParty->members.size() > 1;
    const auto& items = pool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        if (items[slot].ID != item || pool->hasLottedItem(PChar, slot) || pool->hasPassedItem(PChar, slot))
        {
            continue;
        }
        if (selfLotted(pool, PChar, item))
        {
            if (party)
            {
                if (yieldPass(slot))
                {
                    return;
                }
                auto packet = makePacket<GP_CLI_COMMAND_TROPHY_ABSENCE>();
                packet->as<GP_CLI_COMMAND_TROPHY_ABSENCE>()->TrophyItemIndex = slot;
                send(bot, packets, *packet);
                return;
            }
            if (yieldPass(slot))
            {
                return;
            }
            continue;
        }
        if (party && realLot(items[slot], nullptr) && openCopy(pool, item))
        {
            if (yieldPass(slot))
            {
                return;
            }
            continue;
        }
        if (yieldPass(slot))
        {
            return;
        }
        auto* bag = PChar->getStorage(xi::Container::Inventory);
        if (bag == nullptr || bag->GetFreeSlotsCount() == 0)
        {
            return;
        }
        auto  packet = makePacket<GP_CLI_COMMAND_TROPHY_ENTRY>();
        auto* lot    = packet->as<GP_CLI_COMMAND_TROPHY_ENTRY>();
        lot->TrophyItemIndex   = slot;
        lot->PropertyItemIndex = 0;
        send(bot, packets, *packet);
        return;
    }
}

// combatTarget already ran this tick. Sending the attack here, and keeping the tick, is what
// stops the hunt from swapping the focus before the swing starts.
void openSubjobFight(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, CBattleEntity* mob)
{
    standUp(bot, packets, PChar);
    const bool healing = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing);
    if (!healing && !bot.sitting)
    {
        engage(bot, packets, mob);
    }
    goTo(bot, packets, PChar, tick, static_cast<uint16>(PChar->getZone()), mob->loc.p, 4.0f);
}

void armSubjob(Bot& bot, const uint16 index)
{
    if (!bot.mission || !bot.mission->subjob || bot.mission->fact != index)
    {
        bot.mission         = MissionTrip{};
        bot.mission->fact   = index;
        bot.mission->subjob = true;
    }
    bot.mission->subjob = true;
    bot.mission->job    = false;
    bot.mission->lb     = false;
    bot.mission->af     = false;
}

// SUBJOB_FARM_SAFE: every living source is a linking pack. Ask when that path is on, otherwise the caller waits.
static auto subjobPackAsks(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const uint16 item, const uint16 zone) -> bool
{
    if ((subjobAskHelpOn() || subjobHelpersOn() || subjobLevelFirstOn()) && holdSubjobAsk(bot, PChar, tick, item, zone))
    {
        return true;
    }
    return false;
}

// The wait line names the real miss. After two linking-pack waits, ask a player or level instead of another hour.
static auto noteSubjobFarmMiss(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const uint16 item, const uint16 zone, const FarmMiss miss) -> void
{
    if (miss == FarmMiss::Pack && subjobPackWaitAsks(static_cast<int>(bot.subjobPackWaits)))
    {
        bot.subjobPackWaits = 0;
        holdSubjobAsk(bot, PChar, tick, item, zone);
        return;
    }
    if (miss == FarmMiss::Pack)
    {
        if (bot.subjobPackWaits < 2)
        {
            ++bot.subjobPackWaits;
        }
        ShowInfoFmt("bots: {} subjob quest waits: {} for item {}", bot.name, subjobFarmMissText(miss), item);
    }
    else if (miss == FarmMiss::EvenOnly)
    {
        bot.subjobPackWaits = 0;
        ShowInfoFmt("bots: {} subjob quest waits: {} for item {}", bot.name, subjobFarmMissText(miss), item);
    }
    else
    {
        bot.subjobPackWaits = 0;
        ShowInfoFmt("bots: {} subjob quest stopped: {} for item {}", bot.name, subjobFarmMissText(miss), item);
    }
    bot.subjobNext = tick + std::chrono::hours(1);
    if (bot.mission && bot.mission->subjob)
    {
        dropTrip(bot);
    }
}

// 1: this tick is the walk. 0: a farm or a fight has the tick. -1: nothing loaded drops it.
auto huntSubjobItem(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const uint16 item, const uint16 preferZone, const bool allowTough) -> int
{
    // A shop walk has to finish. The activity farm only runs while the bot is alone, and only
    // inside its level window. A party, or a drop a little outside that window, uses the mission
    // farm below: the same loaded-mob index, stood on the spawn, and lotted.
    if (bot.shop || bot.gather || bot.crafting || bot.fishing)
    {
        return 0;
    }
    if (PChar->PParty == nullptr && bot.activity == Activity::Farm && (bot.farmItem == item || bot.wantedItem == item))
    {
        return 0;
    }
    if (PChar->PParty == nullptr && canFarmItem(PChar, item))
    {
        // A nearly full bag makes runFarm stop the farm on the same tick, and the next tick takes it up again.
        // Sell first. Restock already runs on the module tick and frees what a vendor will not take.
        if (!farmStartAllowed(bagNearlyFull(PChar)))
        {
            if (shopSellIfNeeded(bot, PChar, tick) || bot.shop)
            {
                return 0;
            }
        }
        else
        {
            const auto took = seekPlayerItem(bot, packets, PChar, item, 1, tick);
            // took > 0 means the activity farm or a shop started. Later, with nothing started, falls
            // through to the mission farm. That farm has no level window.
            if (took > 0 || bot.shop || bot.gather || bot.crafting || bot.fishing)
            {
                return 0;
            }
        }
    }

    // Already swinging: the rest of think keeps the fight. A focus that is this quest mob,
    // and not yet engaged, keeps the tick so the hunt and the camp walk cannot replace it.
    if (fighting(PChar))
    {
        return 0;
    }
    if (bot.mission && bot.focusTarget != 0 && bot.focusTarget == bot.mission->mobId)
    {
        if (auto* held = livingMob(PChar, bot.focusTarget); held != nullptr)
        {
            const auto con = static_cast<uint8>(charutils::CheckMob(PChar->GetMLevel(), held));
            const bool skipHeld = subjobFarmSafeOn() && PChar->PParty == nullptr;
            const bool pack = skipHeld && sameFamilyBeside(held, PChar->id, tick, bot.mission->farmScan);
            const bool farmSafeTough = skipHeld && !allowTough && roadPickRefused(con, static_cast<int>(held->GetMLevel()), static_cast<int>(PChar->GetMLevel()));
            if (!(pack || farmSafeTough))
            {
                openSubjobFight(bot, packets, PChar, tick, held);
                return 1;
            }
            bot.focusTarget        = 0;
            bot.mission->mobId     = 0;
            bot.mission->farmScan  = {};
        }
    }
    bot.focusTarget = 0;

    auto&      trip   = *bot.mission;
    const bool cached = trip.mobId != 0 && trip.farmScan != timer::time_point{};
    const bool mobUp  = cached && livingMob(PChar, trip.mobId) != nullptr;
    const bool reuse  = mobUp || (cached && tick < trip.farmScan + checkGap());
    std::optional<MissionFarmSpot> spot;
    bool linksOnly = false;
    bool evenMiss  = false;
    const bool skipPacks = subjobFarmSafeOn() && PChar->PParty == nullptr;
    if (reuse)
    {
        spot = MissionFarmSpot{ trip.zone, trip.at, trip.mobId };
    }
    else
    {
        trip.farmScan = tick;
        spot          = farmSpotPrefer(PChar, item, preferZone, allowTough, skipPacks, &linksOnly, &evenMiss);
        if (!spot)
        {
            trip.mobId = 0;
            const auto miss = farmMissOf(linksOnly, evenMiss);
            if (miss == FarmMiss::Pack && subjobPackAsks(bot, PChar, tick, item, preferZone))
            {
                bot.subjobPackWaits = 0;
                return -1;
            }
            if (subjobLevelsFirst(PChar) && holdSubjobAsk(bot, PChar, tick, item, preferZone))
            {
                return -1;
            }
            noteSubjobFarmMiss(bot, PChar, tick, item, preferZone, miss);
            return -1;
        }
        bot.subjobPackWaits = 0;
        trip.zone  = spot->zone;
        trip.at    = spot->pos;
        trip.mobId = spot->mobId;
    }
    trip.act      = MissionAct::Farm;
    bot.farmItem  = item;
    bot.farmGoal  = 1;
    const auto step = goTo(bot, packets, PChar, tick, static_cast<uint16>(spot->zone), spot->pos, 20.0f);
    if (step != Step::Arrived)
    {
        return 1;
    }
    if (auto* mob = livingMob(PChar, spot->mobId); mob != nullptr)
    {
        if (realPlayerAt(spot->zone, mob->loc.p, kPlayerGap) != nullptr)
        {
            bot.focusTarget = 0;
            if (!trip.farmNoted)
            {
                ShowInfoFmt("bots: {} subjob quest yields camp", bot.name);
                trip.farmNoted = true;
            }
            auto away = mob->loc.p;
            away.x += 20.0f;
            goTo(bot, packets, PChar, tick, static_cast<uint16>(spot->zone), away, kStand);
            return 1;
        }
        // SUBJOB_FARM_SAFE: a same-family mob within link range now, including one that walked up after the scan.
        // The cached spot is dropped so the next scan can take a lone source, or wait, or ask.
        if (skipPacks && sameFamilyBeside(mob, PChar->id, tick, trip.farmScan))
        {
            trip.mobId    = 0;
            trip.farmScan = {};
            ShowInfoFmt("bots: {} subjob quest skips a linking pack: {}", bot.name, prettyName(mob->getName()));
            return 1;
        }
        // S415 R52 (5, bug fix): an unpartied runner does not take a Very Tough or worse farm mob (the
        // tough-pick check exempts runners, and this pick had no con check). Vushili THF18 died 1010 times to a lv23-26
        // Ghoul here. The trip stops and waits 30 min; the bot levels or groups meanwhile.
        // SUBJOB_FARM_SAFE: Tough is the same refusal for an unpartied bot (the scripted keep no longer holds it).
        const auto con = static_cast<uint8>(charutils::CheckMob(PChar->GetMLevel(), mob));
        const bool aboveEven = subjob::yieldsAboveEven(subjobLevelFirstOn(), PChar->PParty == nullptr, static_cast<int>(PChar->GetMLevel()), static_cast<int>(subjobSoloLevel()), con);
        const bool farmSafeTough = skipPacks && !allowTough && roadPickRefused(con, static_cast<int>(mob->GetMLevel()), static_cast<int>(PChar->GetMLevel()));
        if (aboveEven || farmSafeTough || questgroup::runnerFarmRefused(PChar->PParty != nullptr, con, allowTough))
        {
            if (aboveEven && holdSubjobAsk(bot, PChar, tick, item, static_cast<uint16>(spot->zone)))
            {
                return -1;
            }
            if (aboveEven)
            {
                return -1;
            }
            const char* why = "farm too hard solo";
            if (questgroup::runnerFarmRefused(PChar->PParty != nullptr, con, allowTough))
            {
                why = "even match only";
            }
            else if (farmSafeTough)
            {
                why = "subjob farm";
            }
            const auto row = rescueRowSuffix(bot, rescueStepKey(bot), "subjob quest farm too hard solo", mob->id, static_cast<uint8>(shard::FightKind::Farm));
            ShowInfoFmt("bots: {} subjob quest farm too hard solo: {} ({}, lv {}{})", bot.name, prettyName(mob->getName()), why, static_cast<int>(mob->GetMLevel()),
                        row);
            trip.mobId = 0;
            stopTrip(bot, tick, "farm too hard solo");
            bot.subjobNext = partyready::extendTo<timer::time_point>(bot.subjobNext, tick + std::chrono::minutes(30));
            return -1;
        }
        trip.farmNoted  = false;
        bot.focusTarget = mob->id;
        trip.mobId      = mob->id;
        openSubjobFight(bot, packets, PChar, tick, mob);
        return 1;
    }
    return 1;
}

auto subjobWalk(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool campLeaderHold) -> bool
{
    // The grass farm owns the bot until it ends. Starting a subjob trip here would make travel() refuse the flies.
    if (bot.woundsFarm)
    {
        return false;
    }
    if (!subjobQuestOn())
    {
        forgetSubjobAsk(bot);
        bot.subjobYieldItem = 0;
        if (bot.mission && bot.mission->subjob)
        {
            dropTrip(bot);
        }
        return false;
    }
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    // Outside the meeting zone a solo cohort member walks home first. The subjob trip stays set.
    if (cohortMeetFirst(bot, PChar) && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
    {
        return false;
    }
    // PARTY_HOLDS_TRIPS. A member's subjob farm is not campLeaderHold (that hold is the leader only).
    if (partyCampBlocksTrip(bot, PChar, withRealPlayer, partytrip::Kind::Subjob, tick))
    {
        const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
        if (zoning && bot.mission && bot.mission->subjob)
        {
            return true;
        }
        // A cutscene, a battlefield, or a swing at this trip's mob keeps a farm already set. It does not start one.
        const bool scene = PChar->PBattlefield != nullptr || PChar->isInEvent() || tripMobFight(bot, PChar);
        const bool have  = bot.mission && bot.mission->subjob;
        if (!scene)
        {
            if (have)
            {
                logPartyCampDrop(bot, "subjob");
                dropTrip(bot);
                releaseSubjobHold(bot);
            }
            return false;
        }
        if (!have)
        {
            return false;
        }
    }
    // A camp party with members already in: do not start or walk a subjob trip this tick. onMission sets it aside.
    // A fight with this trip's mob, a shared circle, and a limit-break party fight are not the hold.
    if (PChar->PBattlefield == nullptr && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange &&
        !tripMobFight(bot, PChar) && campLeaderHold)
    {
        return false;
    }
    // Still recruiting. The trip stays set and does not walk while invitees are on the way.
    if (recruitByLeader(bot.charId) != nullptr && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
    {
        return false;
    }
    if (bot.citizen || bot.hourglass || bot.bag)
    {
        if (bot.mission && bot.mission->subjob)
        {
            dropTrip(bot);
        }
        return false;
    }
    if (supportUnlocked(PChar))
    {
        forgetSubjobAsk(bot);
        bot.subhelpHand = false;
        subhelpForget(bot.charId);
        bot.subjobYieldItem = 0;
        if (bot.subjobQuest != 0 && !bot.subjobNoted)
        {
            const char* name = bot.subjobQuest == 1 ? "The Old Lady" : "Elder Memories";
            ShowInfoFmt("bots: {} unlocks support jobs ({})", bot.name, name);
            bot.subjobNoted = true;
        }
        if (bot.mission && bot.mission->subjob)
        {
            dropTrip(bot);
        }
        return false;
    }
    // An open ask is one player lookup and this tick's tells. It does not scan the farm.
    // The ask switch off forgets it: no poll and no invite. Helpers keep the window.
    if (subjob::forgetAsk(subjobAskHelpOn(), bot.subjobAskPlayer != 0) &&
        !subhelp::keepPlayerYes(subjobHelpersOn(), bot.subjobAskYes || subhelpYesId(bot.charId) != 0))
    {
        if (subjobHelpersOn())
        {
            closeSubjobAsk(bot);
        }
        else
        {
            forgetSubjobAsk(bot);
            subhelpClearWindow(bot.charId);
        }
    }
    if (bot.subjobAskPlayer != 0 || subhelpWindowOpen(bot.charId) || subhelpTaken(bot.charId) || subhelpFailed(bot.charId) || subhelpYesId(bot.charId) != 0)
    {
        const auto ask = pollSubjobAsk(bot, packets, PChar, tick);
        // Wait owns the tick. Job unlocks and the hunt sit below this, and either one walks the
        // bot off before the reply. Yielded does not: that bot goes on to level.
        if (ask == AskTick::Wait && !underAttack(PChar))
        {
            if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
            {
                PChar->PAI->PathFind->Clear();
            }
            return true;
        }
        if (ask != AskTick::Farm)
        {
            return false;
        }
    }
    if (withRealPlayer && !bot.subjobHelp)
    {
        if (bot.mission && bot.mission->subjob && PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return false;
    }
    if (PChar->isInEvent())
    {
        return bot.mission && bot.mission->subjob;
    }
    if (!usable(PChar))
    {
        return false;
    }
    // Already sent back to level. Later ticks do not scan the farm, pause a nation walk, or arm the wait.
    // Having the item, the switch off, or the solo level clears it and the step runs again.
    if (bot.subjobYieldItem != 0)
    {
        const bool haveIt = inventoryCount(PChar, bot.subjobYieldItem) >= 1;
        const bool ready  = !subjobLevelFirstOn() || static_cast<int>(PChar->GetMLevel()) >= static_cast<int>(subjobSoloLevel());
        if (haveIt || ready)
        {
            bot.subjobYieldItem = 0;
        }
        else if (PChar->PParty == nullptr)
        {
            if (bot.mission && bot.mission->subjob)
            {
                dropTrip(bot);
            }
            bot.subjobNext = {};
            releaseSubjobHold(bot);
            return false;
        }
    }
    // A nation trip started after a stop must not clear this wait. Only an open subjob trip continues.
    if (!(bot.mission && bot.mission->subjob) && tick < bot.subjobNext)
    {
        return false;
    }
    // A job quest or a limit break owns this trip. Taking it would retarget every tick.
    if (bot.mission && (bot.mission->job || bot.mission->lb))
    {
        return false;
    }

    const auto which = chooseWhich(PChar);
    const auto quest = which == 0 ? sq::kOldLady : sq::kElder;
    const auto other = which == 0 ? sq::kElder : sq::kOldLady;
    const auto status = questState(PChar, quest);
    const auto prog   = questProg(PChar, quest);
    const auto level  = settings::get<uint8>("main.SUBJOB_QUEST_LEVEL");
    const sq::Row* row = nullptr;
    std::size_t    at  = 0;
    for (std::size_t i = 0; i < std::size(sq::kSteps); ++i)
    {
        const auto& step = sq::kSteps[i];
        if (step.which != static_cast<uint8>(which) || step.status != status)
        {
            continue;
        }
        if (step.status == sq::kAvailable && (questState(PChar, other) != sq::kAvailable || PChar->GetMLevel() < level))
        {
            continue;
        }
        if (step.prog >= 0 && prog != step.prog)
        {
            continue;
        }
        row = &step;
        at  = i;
        break;
    }
    if (row == nullptr)
    {
        if (bot.mission && bot.mission->subjob)
        {
            dropTrip(bot);
        }
        // Under the quest level there is no row. The party scan is not an every-tick cost.
        if (bot.subjobNext < tick + checkGap())
        {
            bot.subjobNext = tick + checkGap();
        }
        return false;
    }

    bot.subjobItem = row->item;

    // armSubjob replaces whatever trip is set. A missing item with no vendor, craft, gather, fish,
    // or loaded drop used to do that and then stop, and the mission runner started a new trip.
    // One farm scan serves the level-first decision and that wait. A trip already walking is left
    // to hunt and goTo, which yield the same way if the drop cannot be taken.
    if (row->item != 0 && inventoryCount(PChar, row->item) < 1 && !(bot.mission && bot.mission->subjob) &&
        !(bot.shop || bot.gather || bot.crafting || bot.fishing || bot.wantItem == row->item || bot.wantedItem == row->item) &&
        !itemHasPlayerSource(PChar, row->item))
    {
        const int  level      = static_cast<int>(PChar->GetMLevel());
        const int  solo       = static_cast<int>(subjobSoloLevel());
        const bool levelFirst = subjobLevelFirstOn() && PChar->PParty == nullptr;
        const bool allowTough = levelFirst && level >= solo;
        bool       linksOnly  = false;
        bool       evenMiss   = false;
        const bool skipPacks  = subjobFarmSafeOn() && PChar->PParty == nullptr;
        const auto spot       = farmSpotPrefer(PChar, row->item, row->zonePrefer, allowTough, skipPacks, &linksOnly, &evenMiss);
        if (levelFirst)
        {
            uint8      con     = 0;
            const bool hasPath = subjob::sourceHasPath(spot.has_value());
            if (spot.has_value())
            {
                con = subjobDropCon(PChar, spot->mobId, spot->maxLevel);
            }
            if (subjob::take(true, level, solo, con, hasPath, false) == subjob::Take::LevelFirst && holdSubjobAsk(bot, PChar, tick, row->item, row->zonePrefer))
            {
                return false;
            }
        }
        if (!spot)
        {
            const auto miss = farmMissOf(linksOnly, evenMiss);
            if (miss == FarmMiss::Pack && subjobPackAsks(bot, PChar, tick, row->item, row->zonePrefer))
            {
                bot.subjobPackWaits = 0;
                return false;
            }
            noteSubjobFarmMiss(bot, PChar, tick, row->item, row->zonePrefer, miss);
            return false;
        }
        bot.subjobPackWaits = 0;
    }

    if (bot.mission && bot.mission->af)
    {
        return false;
    }
    if (bot.mission && !bot.mission->subjob)
    {
        const bool field = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Battlefield);
        const bool plain = bot.mission->act == MissionAct::Walk && !fighting(PChar) && !field;
        if (!plain)
        {
            return false;
        }
        ShowInfoFmt("bots: {} pauses a mission walk for a subjob quest", bot.name);
        dropTrip(bot);
    }

    if (row->status == sq::kAvailable && !bot.subjobStarted)
    {
        ShowInfoFmt("bots: {} starts {}", bot.name, row->name);
        bot.subjobStarted = true;
    }
    bot.subjobQuest = static_cast<uint8>(row->which + 1);

    const auto index = static_cast<uint16>(3000 + at);
    armSubjob(bot, index);

    if (row->item != 0 && inventoryCount(PChar, row->item) < 1)
    {
        lotSubjobItem(bot, packets, PChar, row->item);
        const int  levelNow   = static_cast<int>(PChar->GetMLevel());
        const int  soloNow    = static_cast<int>(subjobSoloLevel());
        const bool allowTough = subjobLevelFirstOn() && PChar->PParty == nullptr && levelNow >= soloNow;
        const auto hunted     = huntSubjobItem(bot, packets, PChar, tick, row->item, row->zonePrefer, allowTough);
        return hunted > 0;
    }
    if (row->item != 0)
    {
        releaseSubjobFarm(bot, row->item);
    }
    if (fighting(PChar))
    {
        return false;
    }
    const std::vector<Peer> peers;
    return runFact(bot, packets, PChar, tick, subjobFacts()[at], peers);
}

// --- limit breaks. LB1 through LB5 are Maat. LB6 through LB10 are the Nomad Moogle, packets only. ---

auto lbFacts() -> std::array<ms::Fact, kLbFactCount>&
{
    static std::array<ms::Fact, kLbFactCount> rows{};
    return rows;
}

auto lbFactAt(const std::size_t index) -> const ms::Fact*
{
    if (index >= kLbFactCount)
    {
        return nullptr;
    }
    return &lbFacts()[index];
}

auto capNow(const CCharEntity* PChar) -> uint8
{
    return PChar->jobs.genkai == 0 ? static_cast<uint8>(50) : PChar->jobs.genkai;
}

auto jeunoQuest(CCharEntity* PChar, const uint16 quest) -> uint8
{
    return static_cast<uint8>(charutils::getQuestStatus(PChar, 3, quest));
}

auto breakParty(const CCharEntity* PChar) -> bool
{
    // A cohort party, a party formParties built, or a real player in the party. One bot alone is none of those.
    return PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->members.size() >= 2;
}

auto otherJobCanLevel(const Bot& bot, const CCharEntity* PChar, const uint8 job) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    const auto cap = capNow(PChar);
    for (const auto& step : bot.goals)
    {
        if (step.kind != GoalKind::Level || step.job == 0 || step.job == job || step.job >= MAX_JOBTYPE)
        {
            continue;
        }
        if ((PChar->jobs.unlocked & (1u << step.job)) == 0 || PChar->jobs.job[step.job] == 0)
        {
            continue;
        }
        if (PChar->jobs.job[step.job] >= step.level || PChar->jobs.job[step.job] >= cap)
        {
            continue;
        }
        return true;
    }
    return false;
}

void noteLimitStart(Bot& bot, const uint8 number)
{
    if (bot.lbActive == number)
    {
        return;
    }
    bot.lbActive = number;
    ShowInfoFmt("bots: {} starts limit break {}", bot.name, static_cast<unsigned>(number));
}

// True when this break's cap is already on the character. The quest script wrote it.
auto noteLimitDone(Bot& bot, CCharEntity* PChar) -> bool
{
    if (bot.lbActive < 1 || bot.lbActive > 10 || PChar == nullptr)
    {
        return false;
    }
    static constexpr uint8 kRaise[] = { 0, 55, 60, 65, 70, 75, 80, 85, 90, 95, 99 };
    const auto             have     = capNow(PChar);
    if (have < kRaise[bot.lbActive])
    {
        return false;
    }
    ShowInfoFmt("bots: {} limit break {} done (cap {})", bot.name, static_cast<unsigned>(bot.lbActive), static_cast<unsigned>(have));
    bot.lbActive      = 0;
    bot.lbJob         = 0;
    bot.lbBlockLogged = 0;
    bot.lbReason.clear();
    bot.lbBlockUntil  = {};
    bot.lbMob         = 0;
    bot.lbMobItem     = 0;
    bot.lbMobAt       = {};
    bot.lbDoorAt      = {};
    bot.lbFollowUntil = {};
    bot.lbMeritJob    = 0;
    if (bot.mission && bot.mission->lb)
    {
        dropTrip(bot);
    }
    return true;
}

void noteLimitBlock(Bot& bot, const uint8 number, const std::string& reason, const timer::time_point tick)
{
    const bool again = bot.lbBlockLogged == number && bot.lbReason == reason && tick < bot.lbBlockUntil;
    bot.lbReason       = reason;
    bot.lbBlockLogged  = number;
    bot.lbBlockUntil   = tick + std::chrono::hours(1);
    bot.lbDoorAt       = {};
    bot.lbMeritJob     = 0;
    if (bot.mission && bot.mission->lb)
    {
        dropTrip(bot);
    }
    if (again)
    {
        return;
    }
    ShowInfoFmt("bots: {} limit break {} blocked ({})", bot.name, static_cast<unsigned>(number), reason);
}

// -1 when the testimony is not in the bag. Otherwise the worn count. Three uses, and the era module spends all three on one entry.
auto testimonyUses(CCharEntity* PChar, const uint16 item) -> int
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr)
    {
        return -1;
    }
    const auto slot = bag->SearchItem(item);
    if (slot == ERROR_SLOTID)
    {
        return -1;
    }
    auto* held = bag->GetItem(slot);
    if (held == nullptr)
    {
        return -1;
    }
    return held->exdata<Exdata::WornItem>().UseCount;
}

// A torn testimony is Rare, so it has to leave the bag before another can drop.
void dropTornTestimony(CCharEntity* PChar, const uint16 item)
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr)
    {
        return;
    }
    const auto slot = bag->SearchItem(item);
    if (slot == ERROR_SLOTID || testimonyUses(PChar, item) < 3)
    {
        return;
    }
    charutils::DropItem(PChar, xi::Container::Inventory, slot, 1, item);
}

void forgetPiece(Bot& bot, const uint16 item)
{
    if (bot.wantedItem == item)
    {
        bot.wantedItem = 0;
    }
    if (bot.wantItem == item)
    {
        bot.wantItem = 0;
    }
    if (bot.farmItem == item)
    {
        bot.farmItem = 0;
        bot.farmGoal = 0;
    }
}

auto lbSlot(const std::size_t index) -> ms::Fact&
{
    auto& fact     = lbFacts()[index];
    fact           = ms::Fact{};
    fact.nation    = 255;
    fact.mission   = 255;
    fact.statusEq  = 255;
    return fact;
}

void fillMaat(ms::Fact& fact, const uint16 cs, const uint32 option, const char* name)
{
    fact.kind   = ms::Kind::Npc;
    fact.zone   = 243;
    fact.npc    = 17772593u;
    fact.x      = 10.877f;
    fact.y      = 3.101f;
    fact.z      = 119.468f;
    fact.csid   = cs;
    fact.option = option;
    fact.name   = name;
}

// Nomad Moogle, Ru'Lude Gardens. The yaml position, not the quest comment's y.
void fillMoogle(ms::Fact& fact, const uint16 cs, const uint32 option, const char* name)
{
    fact.kind   = ms::Kind::Npc;
    fact.zone   = 243;
    fact.npc    = 17772661u;
    fact.x      = 10.012f;
    fact.y      = 2.453f;
    fact.z      = 121.883f;
    fact.csid   = cs;
    fact.option = option;
    fact.name   = name;
}

void fillClick(ms::Fact& fact, const uint16 zone, const uint32 npc, const float x, const float y, const float z, const char* name)
{
    fact.kind  = ms::Kind::Npc;
    fact.zone  = zone;
    fact.npc   = npc;
    fact.x     = x;
    fact.y     = y;
    fact.z     = z;
    fact.quiet = 1;
    fact.name  = name;
}

void armLimit(Bot& bot)
{
    // Called when the break actually walks or holds the camp. A nation trip stays put until then:
    // dropping it on the way into a status check handed the slot back, and the mission runner
    // started another trip on the ticks that returned without an hour block.
    if (bot.mission && !bot.mission->lb)
    {
        dropTrip(bot);
    }
    if (!bot.mission)
    {
        bot.mission = MissionTrip{};
    }
    bot.mission->lb     = true;
    bot.mission->job    = false;
    bot.mission->subjob = false;
    bot.mission->af     = false;
    bot.mission->rank   = false;
    // Only the LB10 merit talk sends an update. walkLimit sets it again after this.
    bot.mission->jobUpdate = false;
}

// True when this tick is owned here. False lets combat, a shop, or the rest of think run.
// update: send a 0x05B update with the same option before the finish (the LB10 merit re-entry).
auto walkLimit(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const std::size_t slot, const bool update = false) -> bool
{
    auto& fact = lbFacts()[slot];
    if (fighting(PChar) && fact.kind != ms::Kind::Nm && fact.kind != ms::Kind::Bcnm)
    {
        armLimit(bot);
        return false;
    }
    armLimit(bot);
    bot.mission->jobUpdate = update;
    bot.lbBlockUntil  = {};
    bot.lbReason.clear();
    bot.lbBlockLogged = 0;
    bot.lbMeritJob    = 0;
    const std::vector<Peer> peers;
    const auto              going = runFact(bot, packets, PChar, tick, fact, peers);
    if (!bot.mission)
    {
        const auto why = bot.lbStop.empty() ? std::string("no path") : bot.lbStop;
        bot.lbStop.clear();
        noteLimitBlock(bot, bot.lbActive, why, tick);
        return false;
    }
    return going;
}

// GetEligibleSeals reads GetMLevel. That is the live roll, and it is 0 or stale while the mob is despawned.
// The spawn range is the check then. Crests never drop while ABYSSEA is off.
auto sealDrop(const CMobEntity* mob, const uint16 item) -> bool
{
    if (mob == nullptr || (item != 1127 && item != 2955 && item != 2956))
    {
        return false;
    }
    const bool up = mob->PAI != nullptr && mob->PAI->IsSpawned() && !mob->isDead();
    if (up)
    {
        for (const auto drop : mob->GetEligibleSeals())
        {
            if (drop == item)
            {
                return true;
            }
        }
        return false;
    }
    const bool abyssea = luautils::IsContentEnabled("ABYSSEA");
    const auto lo      = mob->m_minLevel;
    const auto hi      = mob->m_maxLevel;
    if (item == 1127)
    {
        if (lo < 50 || hi < 50)
        {
            return false;
        }
        return !abyssea || lo < 80;
    }
    if (!abyssea)
    {
        return false;
    }
    if (item == 2955)
    {
        return lo >= 70 && hi >= 70;
    }
    return lo >= 80 && hi >= 80;
}

auto sealLabel(const uint16 item) -> const char*
{
    if (item == 2955)
    {
        return "kindred crest";
    }
    if (item == 2956)
    {
        return "high kindred crest";
    }
    return "kindred seal";
}

// A field the walk can enter. The current zone always counts. Sky, past zones, and instances do not.
auto sealZone(const CCharEntity* PChar, const xi::ZoneId zone) -> bool
{
    if (PChar->getZone() == zone)
    {
        return true;
    }
    if (battlefieldMap(zone) || eventArea(zone) || afterEra(static_cast<uint16>(zone)) || !zoneLocal(zone) || static_cast<uint16>(zone) == 168)
    {
        return false;
    }
    auto* area = zoneutils::GetZone(zone);
    if (area == nullptr)
    {
        return false;
    }
    const auto type = static_cast<uint16>(area->GetTypeMask());
    if ((type & static_cast<uint16>(xi::ZoneType::Instanced)) != 0)
    {
        return false;
    }
    if ((type & (static_cast<uint16>(xi::ZoneType::Outdoors) | static_cast<uint16>(xi::ZoneType::Dungeon))) == 0)
    {
        return false;
    }
    const auto past = [](const std::string_view name) {
        return name.size() >= 2 && name.ends_with("_s");
    };
    if (past(xi::data::EnumTraits<xi::ZoneId>::toName(zone)) && !past(xi::data::EnumTraits<xi::ZoneId>::toName(PChar->getZone())))
    {
        return false;
    }
    return true;
}

// A loaded normal mob the server can roll this seal or crest on. Not a battlefield.
auto sealMob(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const uint16 item) -> CMobEntity*
{
    // The cache is one item. A seal mob must not be reused for a crest inside the same gap.
    if (bot.lbMob != 0 && bot.lbMobItem == item && tick < bot.lbMobAt + checkGap())
    {
        if (auto* held = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(bot.lbMob, TYPE_MOB)); held != nullptr && sealDrop(held, item))
        {
            return held;
        }
    }
    CMobEntity* best  = nullptr;
    int         score = 100000;
    const int   level = static_cast<int>(PChar->GetMLevel());
    zoneutils::ForEachZone([&](CZone* zone) {
        if (zone == nullptr)
        {
            return;
        }
        const auto id = static_cast<uint16>(zone->GetID());
        if (battlefieldMap(static_cast<xi::ZoneId>(id)) || id == 168)
        {
            return;
        }
        snapshotMobs(zone, [&](CMobEntity* mob) {
            if (mob == nullptr || mob->m_Type != xi::MobType::Normal || mob->PMaster != nullptr || !sealDrop(mob, item))
            {
                return;
            }
            if (mob->m_SpawnPoint.x == 0.0f && mob->m_SpawnPoint.z == 0.0f)
            {
                return;
            }
            if (!sealZone(PChar, mob->getZone()))
            {
                return;
            }
            const int diff = static_cast<int>(mob->m_maxLevel) - level;
            int       rank = diff < 0 ? -diff : diff;
            // The current zone wins over a closer level match on the other side of the world.
            if (mob->getZone() == PChar->getZone())
            {
                rank -= 100;
            }
            if (!mob->isDead() && mob->PAI != nullptr && mob->PAI->IsSpawned())
            {
                rank -= 5;
            }
            if (rank < score)
            {
                best  = mob;
                score = rank;
            }
        });
    });
    if (best != nullptr)
    {
        bot.lbMob     = best->id;
        bot.lbMobItem = item;
        bot.lbMobAt   = tick;
    }
    return best;
}

// have: the bag already holds the piece. step: what the caller returns when it does not.
struct Piece
{
    bool have{};
    bool step{};
};

// The piece is not in the bag. The other card job levels when it still can. Otherwise the piece is bought,
// crafted, gathered, or hunted. Kindred's Seals are not on the static drop list; the seal roll is the hunt.
// A shop or a farm cannot travel while a mission trip is set, so the trip is dropped for that fetch.
auto needPiece(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const uint8 number, const uint8 job, const uint16 item, const uint16 qty) -> Piece
{
    if (inventoryCount(PChar, item) >= qty)
    {
        forgetPiece(bot, item);
        return { true, false };
    }
    if (otherJobCanLevel(bot, PChar, job))
    {
        bot.wantedItem = item;
        bot.wantItem   = item;
        if (bot.farmItem == item)
        {
            bot.farmItem = 0;
            bot.farmGoal = 0;
        }
        noteLimitBlock(bot, number, fmt::format("missing {}", item), tick);
        return { false, false };
    }
    if (item == 1127 || item == 2955 || item == 2956)
    {
        bot.wantedItem = item;
        bot.wantItem   = item;
        // sealDrop is false for every crest while ABYSSEA is off, so the world scan could only come back empty.
        auto* mob = item == 1127 || luautils::IsContentEnabled("ABYSSEA") ? sealMob(bot, PChar, tick, item) : nullptr;
        if (mob == nullptr)
        {
            // Kindred's Seals only come from the seal roll. Crests, with ABYSSEA off, fall through
            // to the normal fetch. That fetch blocks with "no source" when it also has nowhere to look.
            if (item == 1127)
            {
                noteLimitBlock(bot, number, "no source", tick);
                return { false, false };
            }
        }
        else
        {
            auto& fact = lbSlot(76);
            fact.kind  = ms::Kind::Nm;
            fact.zone  = static_cast<uint16>(mob->getZone());
            fact.npc   = mob->id;
            fact.x     = mob->m_SpawnPoint.x;
            fact.y     = mob->m_SpawnPoint.y;
            fact.z     = mob->m_SpawnPoint.z;
            fact.name  = sealLabel(item);
            return { false, walkLimit(bot, packets, PChar, tick, 76) };
        }
    }
    const bool ours = bot.wantItem == item || bot.farmItem == item || bot.wantedItem == item;
    const bool busy = ours && (bot.shop.has_value() || bot.gather.has_value() || bot.crafting.has_value() || bot.fishing.has_value() ||
                               bot.activity == Activity::Farm || bot.activity == Activity::Gather || bot.activity == Activity::Fish ||
                               bot.activity == Activity::Craft);
    if (bot.mission && bot.mission->lb)
    {
        dropTrip(bot);
    }
    bot.wantedItem  = item;
    bot.wantItem    = item;
    bot.farmItem    = item;
    bot.farmGoal    = qty;
    bot.missionNext = tick + checkGap();
    if (busy)
    {
        // The nation runner can take the slot back after the short gap while this shop or farm
        // is still going. End that walk. dropFocus would zero the farm item already being collected.
        if (bot.mission && !bot.mission->lb)
        {
            // The shop or the farm owns the walk. Ending the nation slot is not a clash when it does not hold it.
            endQuietWalk(bot.charId, arbiter::PlanKind::Mission);
            bot.mission.reset();
        }
        return { false, false };
    }
    // A fetch that starts its own zone-line walk replaces this. One that does not leaves the nation route.
    const auto routeBefore = routeGoal(bot.charId);
    const auto took        = seekPlayerItem(bot, packets, PChar, item, qty, tick);
    if (took < 0)
    {
        bot.farmItem = 0;
        bot.farmGoal = 0;
        // noteLimitBlock drops a limit-break trip only. A nation walk stays, and the hour holds.
        noteLimitBlock(bot, number, "no source", tick);
    }
    else if (took > 0 && bot.mission && !bot.mission->lb)
    {
        // The shop or the farm has started. dropFocus would zero farmItem, so the testimony
        // farm counts item 0. The slot still has to be empty so the nation walk does not keep it.
        // End the route only when the fetch did not replace it. A later or a no-source leaves the trip alone.
        bot.mission.reset();
        if (routeGoal(bot.charId) == routeBefore)
        {
            endRoute(bot.charId, arbiter::PlanKind::Mission);
        }
    }
    return { false, false };
}

// canChangeJob refuses for a party, a fight, or being out of town. That clears on its own. It is not an hour block.
auto jobChangeWaits(Bot& bot, CCharEntity* PChar) -> bool
{
    if (!settingOr<bool>("bots.JOB_CHANGE", false) || PChar == nullptr)
    {
        return false;
    }
    if (PChar->PParty != nullptr || PChar->isInEvent() || PChar->m_PMonstrosity != nullptr || bot.citizen || bot.gather || bot.fishing ||
        bot.crafting || bot.activity != Activity::None)
    {
        return true;
    }
    if (PChar->isDead() || PChar->status != xi::Status::Normal)
    {
        return true;
    }
    if (PChar->PAI != nullptr && (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr))
    {
        return true;
    }
    const bool town = PChar->loc.zone != nullptr &&
                      ((static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0 || PChar->inMogHouse() ||
                       PChar->loc.zone->CanUseMisc(xi::ZoneMisc::Mogmenu));
    if (!town)
    {
        return true;
    }
    const auto minutes = settingOr<uint32>("bots.JOB_CHANGE_MINUTES", 120);
    if (minutes == 0)
    {
        return false;
    }
    const auto played = static_cast<int32>(timer::count_seconds(PChar->GetPlayTime(true)));
    const auto at     = PChar->getCharVar("bot-job-play");
    return at > 0 && played < at + static_cast<int32>(minutes) * 60;
}

auto partyMateNear(const CCharEntity* PChar, const position_t& at, const float range) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member == nullptr || member == PChar || member->loc.zone == nullptr || member->getZone() != PChar->getZone())
        {
            continue;
        }
        if (distance(member->loc.p, at) <= range)
        {
            return true;
        }
    }
    return false;
}

// A party member whose limit-break trip is a follow into Horlais. The leader's door clock
// waits this walk out. The member may be on another break, or on none.
auto memberFollowingIn(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    for (auto* member : PChar->PParty->members)
    {
        auto* ch = dynamic_cast<CCharEntity*>(member);
        if (ch == nullptr || ch == PChar)
        {
            continue;
        }
        auto* who = missionBot(ch->id);
        if (who == nullptr || !who->mission || !who->mission->lb || who->mission->act != MissionAct::Follow)
        {
            continue;
        }
        if (static_cast<uint16>(who->mission->zone) == 139 || (ch->loc.zone != nullptr && static_cast<uint16>(ch->getZone()) == 139))
        {
            return true;
        }
    }
    return false;
}

// The leader walks to the camp and stands there. The click and the fight wait until a member arrives.
auto holdLimitCamp(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const uint8 number, const uint16 zone, const position_t& camp) -> bool
{
    if (!bot.mission)
    {
        bot.mission = MissionTrip{};
    }
    armLimit(bot);
    bot.mission->zone = static_cast<xi::ZoneId>(zone);
    bot.mission->act  = MissionAct::Walk;
    goTo(bot, packets, PChar, tick, zone, camp, 20.0f);
    if (!bot.mission)
    {
        const auto why = bot.lbStop.empty() ? std::string("no path") : bot.lbStop;
        bot.lbStop.clear();
        noteLimitBlock(bot, number, why, tick);
        return false;
    }
    return true;
}

// A member whose leader is on the LB2 field walk. Once the leader is fighting and this bot is close, combat assists.
auto followLimitParty(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar->PParty == nullptr || leaderChar(PChar) == PChar)
    {
        return false;
    }
    // A job quest or a nation trip stays put. An lb follow trip is this walk.
    if (bot.mission && !bot.mission->lb)
    {
        return false;
    }
    auto* lead    = leaderChar(PChar);
    auto* leadBot = lead != nullptr ? missionBot(lead->id) : nullptr;
    const auto leadZone  = lead != nullptr ? static_cast<uint16>(lead->getZone()) : static_cast<uint16>(0);
    const auto tripZone  = leadBot != nullptr && leadBot->mission ? static_cast<uint16>(leadBot->mission->zone) : static_cast<uint16>(0);
    const bool oldSchool = settings::get<bool>("main.OLDSCHOOL_G2");
    // LB2 is the old-school mountain fight. Beyond Infinity is a party fight on its own.
    const bool mountains = oldSchool && leadBot != nullptr && leadBot->lbActive == 2 && (leadZone == 112 || tripZone == 112);
    // Any party member follows. The quest check is the entry rule, not the walk: completed 137
    // is allowed in, and a member who is not on the quest still has to reach the door.
    const bool infinity = leadBot != nullptr && leadBot->lbActive == 10 && (leadZone == 139 || tripZone == 139);
    const bool field = lead != nullptr && lead->loc.zone != nullptr && leadBot != nullptr && leadBot->mission && leadBot->mission->lb &&
                       (mountains || infinity);
    if (!field)
    {
        if (bot.mission && bot.mission->lb && bot.mission->act == MissionAct::Follow)
        {
            dropTrip(bot);
        }
        return false;
    }
    // Combat assist once this member is in the fight. An aggro at the door must not drop the
    // follow: the leader will not register until this bot is near it, and followIn only talks
    // after the leader is already inside.
    const bool memberInside = PChar->PBattlefield != nullptr;
    const bool leadFight    = lead->PAI != nullptr && (lead->PAI->IsEngaged() || lead->GetBattleTarget() != nullptr);
    if ((!infinity || memberInside) && lead->getZone() == PChar->getZone() && distance(PChar->loc.p, lead->loc.p) <= 15.0f &&
        (leadFight || fighting(PChar)))
    {
        if (bot.mission && bot.mission->act == MissionAct::Follow)
        {
            dropTrip(bot);
        }
        return false;
    }
    // The door wait already ended. Leave this bot's own trip alone: it may be on another break.
    // A body already inside the arena falls through and keeps fighting.
    if (infinity && tick < bot.lbFollowUntil && PChar->PBattlefield == nullptr)
    {
        if (bot.mission && bot.mission->lb && bot.mission->act == MissionAct::Follow)
        {
            dropTrip(bot);
        }
        return false;
    }
    if (!bot.mission)
    {
        bot.mission = MissionTrip{};
    }
    armLimit(bot);
    bot.mission->act  = MissionAct::Follow;
    bot.mission->zone = lead->getZone();
    // Beyond Infinity. Qualified or not, stand at the burning circle so the leader can register.
    // followIn talks a member the server has cleared, and it only runs when this returns false.
    // onLimitBreak returns out of the tick when this returns true, so the door talk would never run.
    if (infinity)
    {
        const auto* circle = beyondCircle();
        if (circle != nullptr)
        {
            const auto door    = spotAt(circle->ex, circle->ey, circle->ez);
            const bool allowed = mayEnter(PChar, *circle);
            const bool inZone  = static_cast<uint16>(PChar->getZone()) == circle->zone;
            const bool leaderInside = lead->PBattlefield != nullptr;
            const bool clearedIn    = PChar->StatusEffectContainer != nullptr &&
                                      PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Battlefield);
            bot.mission->zone = static_cast<xi::ZoneId>(circle->zone);
            if (allowed && inZone)
            {
                armCircleDoor(bot, PChar);
                if (leaderInside && clearedIn)
                {
                    bot.lbDoorAt = {};
                    return false;
                }
            }
            // The hour from a door timeout is already running. Do not start the clock over,
            // and do not leave a Follow trip that refuses every other zone move.
            if (bot.lbReason == "party" && tick < bot.lbBlockUntil && !(allowed && clearedIn))
            {
                if (bot.mission && bot.mission->lb && bot.mission->act == MissionAct::Follow)
                {
                    dropTrip(bot);
                }
                return false;
            }
            if (allowed && !inZone)
            {
                shadowCircle(bot, packets, PChar, tick, *circle);
                return true;
            }
            // The 15 minutes is the wait at the door, not the walk from Jeuno. Timing out
            // drops the follow. It does not hour-block this bot or log it as limit break 10.
            if (!clearedIn)
            {
                const bool atDoor = inZone && distance(PChar->loc.p, door) <= 20.0f;
                if (!atDoor)
                {
                    bot.lbDoorAt = {};
                }
                else
                {
                    constexpr auto kDoorHold = std::chrono::minutes(15);
                    if (bot.lbDoorAt == timer::time_point{})
                    {
                        bot.lbDoorAt = tick;
                    }
                    else if (tick >= bot.lbDoorAt + kDoorHold)
                    {
                        if (bot.mission && bot.mission->lb && bot.mission->act == MissionAct::Follow)
                        {
                            dropTrip(bot);
                        }
                        bot.lbFollowUntil = tick + std::chrono::hours(1);
                        return false;
                    }
                }
            }
            goTo(bot, packets, PChar, tick, circle->zone, door, 8.0f);
            if (!bot.mission)
            {
                return false;
            }
            bot.mission->act = MissionAct::Follow;
            return true;
        }
    }
    goTo(bot, packets, PChar, tick, static_cast<uint16>(lead->getZone()), lead->loc.p, 8.0f);
    if (!bot.mission)
    {
        return false;
    }
    bot.mission->act = MissionAct::Follow;
    return true;
}

// Short of the merits the script spends. Logged once, and not hour-blocked: the capped job has to
// keep camping or the exp bar never fills and the merits never arrive.
auto meritsShort(Bot& bot, CCharEntity* PChar, const uint8 number, const uint8 need) -> bool
{
    const auto* points = PChar->PMeritPoints.get();
    const auto  have   = points != nullptr ? points->GetMeritPoints() : static_cast<uint8>(0);
    if (have > need)
    {
        if (bot.lbReason == "merits")
        {
            bot.lbReason.clear();
            bot.lbBlockLogged = 0;
            bot.lbMeritJob    = 0;
        }
        return false;
    }
    if (!(bot.lbBlockLogged == number && bot.lbReason == "merits"))
    {
        bot.lbReason      = "merits";
        bot.lbBlockLogged = number;
        ShowInfoFmt("bots: {} limit break {} blocked (merits)", bot.name, static_cast<unsigned>(number));
    }
    bot.lbMeritJob = static_cast<uint8>(PChar->GetMJob());
    bot.lbBlockUntil = {};
    if (bot.mission && bot.mission->lb)
    {
        dropTrip(bot);
    }
    // The capped job camps while this wait lasts. Otherwise the goal stays Limit, goalLeveling
    // stays false, and the bot sits in town and never fills the exp bar.
    if (bot.goalSteer)
    {
        bot.goalLeveling     = true;
        const auto soloBelow = settingOr<uint32>("bots.SOLO_BELOW", 10);
        const auto job       = static_cast<uint8>(PChar->GetMJob());
        const auto jobLevel  = job < MAX_JOBTYPE ? PChar->jobs.job[job] : static_cast<uint8>(0);
        bot.goalSeek         = soloBelow > 0 && static_cast<uint32>(jobLevel) >= soloBelow;
    }
    return true;
}

auto moogleTalk(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const std::size_t slot, const uint16 cs, const uint32 option, const char* name,
                const bool update = false) -> bool
{
    fillMoogle(lbSlot(slot), cs, option, name);
    return walkLimit(bot, packets, PChar, tick, slot, update);
}

// LB6 through LB10. The Nomad Moogle scripts. Packets only. The server writes the cap.
auto higherLimit(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const uint8 number, const uint8 job) -> bool
{
    const auto level = PChar->GetMLevel();
    const auto cap   = capNow(PChar);
    const bool ki    = hasKi(PChar, 606);

    auto fetch = [&](const uint16 item, const uint16 qty) -> std::optional<bool> {
        if (inventoryCount(PChar, item) >= qty)
        {
            return std::nullopt;
        }
        const auto piece = needPiece(bot, packets, PChar, tick, number, job, item, qty);
        if (piece.have)
        {
            return std::nullopt;
        }
        return std::optional<bool>{ piece.step };
    };

    switch (number)
    {
        case 6:
        {
            const auto status = jeunoQuest(PChar, 133);
            if (status == 2)
            {
                if (cap < 80)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                }
                return false;
            }
            if (status == 0)
            {
                if (level != 75 || cap != 75)
                {
                    noteLimitBlock(bot, number, "level", tick);
                    return false;
                }
                // Option 4 is the key item. Option 5 accepts. The default moogle event is the same csid.
                return moogleTalk(bot, packets, PChar, tick, ki ? 78 : 77, 10045, ki ? 5u : 4u, ki ? "lb6 accept" : "lb6 key");
            }
            if (meritsShort(bot, PChar, number, 2))
            {
                return false;
            }
            if (const auto held = fetch(1127, 5); held.has_value())
            {
                return *held;
            }
            auto& fact = lbSlot(79);
            fillMoogle(fact, 10135, 0, "lb6 trade");
            fact.items[0]  = 1127;
            fact.counts[0] = 5;
            fact.nItems    = 1;
            return walkLimit(bot, packets, PChar, tick, 79);
        }
        case 7:
        {
            const auto status = jeunoQuest(PChar, 134);
            if (status == 2)
            {
                if (cap < 85)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                }
                return false;
            }
            if (status == 0)
            {
                if (jeunoQuest(PChar, 133) != 2 || !ki)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                    return false;
                }
                if (level <= 75 || cap != 80)
                {
                    noteLimitBlock(bot, number, "level", tick);
                    return false;
                }
                return moogleTalk(bot, packets, PChar, tick, 80, 10045, 7, "lb7 accept");
            }
            if (meritsShort(bot, PChar, number, 3))
            {
                return false;
            }
            if (const auto held = fetch(2955, 5); held.has_value())
            {
                return *held;
            }
            auto& fact = lbSlot(81);
            fillMoogle(fact, 10136, 0, "lb7 trade");
            fact.items[0]  = 2955;
            fact.counts[0] = 5;
            fact.nItems    = 1;
            return walkLimit(bot, packets, PChar, tick, 81);
        }
        case 8:
        {
            const auto status = jeunoQuest(PChar, 135);
            if (status == 2)
            {
                if (cap < 90)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                }
                return false;
            }
            if (status == 0)
            {
                if (jeunoQuest(PChar, 134) != 2 || !ki)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                    return false;
                }
                if (level <= 80 || cap != 85)
                {
                    noteLimitBlock(bot, number, "level", tick);
                    return false;
                }
                return moogleTalk(bot, packets, PChar, tick, 82, 10045, 9, "lb8 accept");
            }
            if (PChar->getCharVar("Quest[3][135]Prog") < 1)
            {
                if (meritsShort(bot, PChar, number, 4))
                {
                    return false;
                }
                if (const auto held = fetch(2955, 10); held.has_value())
                {
                    return *held;
                }
                auto& fact = lbSlot(83);
                fillMoogle(fact, 10137, 0, "lb8 trade");
                fact.items[0]  = 2955;
                fact.counts[0] = 10;
                fact.nItems    = 1;
                return walkLimit(bot, packets, PChar, tick, 83);
            }
            // The finish option the script accepts. The minigame updates are not required.
            return moogleTalk(bot, packets, PChar, tick, 84, 10161, 254, "lb8 finish");
        }
        case 9:
        {
            const auto status = jeunoQuest(PChar, 136);
            if (status == 2)
            {
                if (cap < 95)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                }
                return false;
            }
            if (status == 0)
            {
                if (jeunoQuest(PChar, 135) != 2 || !ki)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                    return false;
                }
                if (level <= 85 || cap != 90)
                {
                    noteLimitBlock(bot, number, "level", tick);
                    return false;
                }
                // Option 12 rejects the contract. Never send it.
                return moogleTalk(bot, packets, PChar, tick, 85, 10045, 11, "lb9 accept");
            }
            if (PChar->getCharVar("Quest[3][136]Prog") < 1)
            {
                const auto which = PChar->getCharVar("Quest[3][136]itemWanted");
                if (which < 1)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                    return false;
                }
                static constexpr uint16 kWanted[] = { 503, 613, 2757, 538, 541, 2759, 576, 553, 16656, 2758 };
                const auto              item     = kWanted[(which - 1) % 10];
                if (meritsShort(bot, PChar, number, 9))
                {
                    return false;
                }
                if (const auto held = fetch(2955, 1); held.has_value())
                {
                    return *held;
                }
                if (const auto held = fetch(item, 1); held.has_value())
                {
                    return *held;
                }
                auto& fact = lbSlot(86);
                fillMoogle(fact, 10191, 0, "lb9 trade");
                fact.items[0]  = 2955;
                fact.counts[0] = 1;
                fact.items[1]  = item;
                fact.counts[1] = 1;
                fact.nItems    = 2;
                return walkLimit(bot, packets, PChar, tick, 86);
            }
            // 600 is inside the script's winning window, 540 through 659.
            return moogleTalk(bot, packets, PChar, tick, 87, 10192, 600, "lb9 finish");
        }
        case 10:
        {
            const auto quest    = jeunoQuest(PChar, 137);
            const auto prelude  = jeunoQuest(PChar, 170);
            if (quest == 2)
            {
                if (cap < 99)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                }
                return false;
            }
            if (quest == 0 && prelude == 0)
            {
                if (jeunoQuest(PChar, 136) != 2 || !ki)
                {
                    noteLimitBlock(bot, number, "no path", tick);
                    return false;
                }
                if (level <= 90 || cap != 95)
                {
                    noteLimitBlock(bot, number, "level", tick);
                    return false;
                }
                // Any finish begins the quest. Option 0 does not warp.
                return moogleTalk(bot, packets, PChar, tick, 88, 10194, 0, "lb10 prelude");
            }
            if (quest == 0 && prelude == 1)
            {
                if (PChar->getCharVar("Quest[3][170]tradeCompleted") < 1)
                {
                    if (const auto held = fetch(3541, 1); held.has_value())
                    {
                        return *held;
                    }
                    auto& fact = lbSlot(89);
                    // Option 13 completes Prelude and starts Beyond Infinity. Option 14 does the same and warps.
                    fillMoogle(fact, 10045, 13, "lb10 stone");
                    fact.items[0]  = 3541;
                    fact.counts[0] = 1;
                    fact.nItems    = 1;
                    return walkLimit(bot, packets, PChar, tick, 89);
                }
                // Option 13 completes Prelude and starts Beyond Infinity. The warp is the leader's option 16.
                return moogleTalk(bot, packets, PChar, tick, 90, 10045, 13, "lb10 prelude done");
            }
            if (quest == 0)
            {
                if (prelude != 2 || !ki || level <= 90 || cap != 95)
                {
                    noteLimitBlock(bot, number, prelude == 2 ? "level" : "no path", tick);
                    return false;
                }
                // Option 13 begins the quest. Option 14 begins it and warps. The clasp is already the prelude reward.
                return moogleTalk(bot, packets, PChar, tick, 91, 10045, 13, "lb10 accept");
            }
            // The clasp is deleted the moment the registrant enters Horlais. Crests, the door hold,
            // and the win talk all wait until this bot is outside. LB5 stays on its burning circle the same way.
            if (PChar->PBattlefield != nullptr && static_cast<uint16>(PChar->getZone()) == 139)
            {
                const auto* circle = beyondCircle();
                auto&       fact   = lbSlot(95);
                fact.kind          = ms::Kind::Bcnm;
                fact.nation        = 255;
                fact.mission       = 0;
                fact.zone          = circle->zone;
                fact.npc           = circle->entry;
                fact.x             = circle->ex;
                fact.y             = circle->ey;
                fact.z             = circle->ez;
                fact.name          = "beyond infinity";
                return walkLimit(bot, packets, PChar, tick, 95);
            }
            if (PChar->getCharVar("Quest[3][137]Prog") >= 1)
            {
                return moogleTalk(bot, packets, PChar, tick, 94, 10139, 0, "lb10 done");
            }
            if (!hasKi(PChar, 2053))
            {
                // A lost fight: the script gives the clasp back for 1 merit point (update 9) or for
                // 5 High Kindred's Crests (event 10195). Neither talk warps here. Option 17 and the
                // crest trade's option 16 warp whoever talks, and a member must not reach Horlais
                // before its leader. With the clasp back, the leader's option 16 below is the warp.
                // Five crests already in the bag go first. They do not drop while ABYSSEA is off.
                if (inventoryCount(PChar, 2956) >= 5 || luautils::IsContentEnabled("ABYSSEA"))
                {
                    const auto* points = PChar->PMeritPoints.get();
                    const bool  merit  = points != nullptr && points->GetMeritPoints() >= 1;
                    if (inventoryCount(PChar, 2956) >= 5 || !merit)
                    {
                        if (const auto held = fetch(2956, 5); held.has_value())
                        {
                            return *held;
                        }
                        // Any finish takes the crests and gives the clasp. Option 0 does not warp.
                        auto& fact = lbSlot(93);
                        fillMoogle(fact, 10195, 0, "lb10 crests");
                        fact.items[0]  = 2956;
                        fact.counts[0] = 5;
                        fact.nItems    = 1;
                        return walkLimit(bot, packets, PChar, tick, 93);
                    }
                }
                // The merit re-entry. Update 9 spends the point, and finish 9 (not 0, not a warp
                // option) gives the clasp. Short of a merit, the capped job camps for one.
                if (meritsShort(bot, PChar, number, 0))
                {
                    return false;
                }
                return moogleTalk(bot, packets, PChar, tick, 96, 10045, 9, "lb10 clasp", true);
            }
            if (static_cast<uint16>(PChar->getZone()) != 139)
            {
                bot.lbDoorAt = {};
                // Only the leader warps. A member who lands in Horlais first is not on a Follow
                // trip yet, and the next tick would hour-block them before the leader arrives.
                if (leaderChar(PChar) != PChar)
                {
                    auto* lead    = leaderChar(PChar);
                    auto* leadBot = lead != nullptr ? missionBot(lead->id) : nullptr;
                    if (leadBot != nullptr && leadBot->lbActive == 10)
                    {
                        return false;
                    }
                    noteLimitBlock(bot, number, "party", tick);
                    return false;
                }
                return moogleTalk(bot, packets, PChar, tick, 92, 10045, 16, "lb10 warp");
            }
            if (leaderChar(PChar) != PChar)
            {
                // followLimitParty walks this bot to the door and returns false only so followIn
                // can talk. That trip is still Follow. A member already inside is fighting, and
                // the copied Battlefield effect means registration has started.
                const bool following = bot.mission && bot.mission->lb && bot.mission->act == MissionAct::Follow;
                const bool inside    = PChar->PBattlefield != nullptr;
                const bool clearedIn = PChar->StatusEffectContainer != nullptr &&
                                       PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Battlefield);
                if (following || inside || clearedIn)
                {
                    return false;
                }
                // The door hold already logged this hour. Extending it every tick never lets it end.
                if (bot.lbReason == "party" && tick < bot.lbBlockUntil)
                {
                    return false;
                }
                // The leader is on this break but not at the door yet. Wait out the same 15
                // minutes. Blocking on the first tick sends the member away before they can register.
                auto* lead    = leaderChar(PChar);
                auto* leadBot = lead != nullptr ? missionBot(lead->id) : nullptr;
                if (leadBot != nullptr && leadBot->lbActive == 10)
                {
                    const auto* circle = beyondCircle();
                    const auto  door   = spotAt(circle->ex, circle->ey, circle->ez);
                    // The follow already waited at the door. This bot is on the break, so the hour block is its own.
                    if (tick < bot.lbFollowUntil)
                    {
                        noteLimitBlock(bot, number, "party", tick);
                        return false;
                    }
                    if (distance(PChar->loc.p, door) > 20.0f)
                    {
                        bot.lbDoorAt = {};
                        return holdLimitCamp(bot, packets, PChar, tick, number, 139, door);
                    }
                    constexpr auto kDoorHold = std::chrono::minutes(15);
                    if (bot.lbDoorAt == timer::time_point{})
                    {
                        bot.lbDoorAt = tick;
                    }
                    else if (tick >= bot.lbDoorAt + kDoorHold)
                    {
                        noteLimitBlock(bot, number, "party", tick);
                        return false;
                    }
                    return holdLimitCamp(bot, packets, PChar, tick, number, 139, door);
                }
                noteLimitBlock(bot, number, "party", tick);
                return false;
            }
            if (!breakParty(PChar))
            {
                noteLimitBlock(bot, number, "party", tick);
                return false;
            }
            if (zoning(PChar))
            {
                armLimit(bot);
                return true;
            }
            const auto* circle = beyondCircle();
            const auto  door   = spotAt(circle->ex, circle->ey, circle->ez);
            if (distance(PChar->loc.p, door) > 20.0f || !partyMateNear(PChar, door, 30.0f))
            {
                // A member still walking to Horlais does not burn the 15 minutes.
                // The clock starts once that Follow trip is gone.
                constexpr auto kDoorHold = std::chrono::minutes(15);
                if (memberFollowingIn(PChar))
                {
                    bot.lbDoorAt = tick;
                }
                else if (bot.lbDoorAt == timer::time_point{})
                {
                    bot.lbDoorAt = tick;
                }
                else if (tick >= bot.lbDoorAt + kDoorHold)
                {
                    noteLimitBlock(bot, number, "party", tick);
                    return false;
                }
                return holdLimitCamp(bot, packets, PChar, tick, number, 139, door);
            }
            bot.lbDoorAt = {};
            auto& fact   = lbSlot(95);
            fact.kind    = ms::Kind::Bcnm;
            fact.nation  = 255;
            fact.mission = 0;
            fact.zone    = circle->zone;
            fact.npc     = circle->entry;
            fact.x       = circle->ex;
            fact.y       = circle->ey;
            fact.z       = circle->ez;
            fact.name    = "beyond infinity";
            return walkLimit(bot, packets, PChar, tick, 95);
        }
        default:
            return false;
    }
}

auto limitBreak(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool campLeaderHold) -> bool
{
    // The grass farm owns the bot until it ends. A break started now cannot zone the farm, and its dropTrip
    // would clear the farm item while the hunt is still running.
    if (bot.woundsFarm)
    {
        return false;
    }
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (noteLimitDone(bot, PChar))
    {
        return false;
    }
    // Cohort bots, and a pool bot while POOL_ERRANDS is on. Anyone else drops a leftover break.
    const bool errand = endgameBot(bot) || poolErrandBot(bot);
    if (!errand)
    {
        if (bot.mission && bot.mission->lb)
        {
            dropTrip(bot);
        }
        return false;
    }
    if (bot.citizen || bot.hourglass || bot.bag)
    {
        return false;
    }
    if (withRealPlayer)
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return false;
    }
    if (eventArea(PChar->getZone()))
    {
        if (bot.mission && bot.mission->lb)
        {
            dropTrip(bot);
        }
        return false;
    }
    // A camp party with members already in: do not arm or walk a limit break. onMission sets it aside. A fight
    // already under way (battlefield, cutscene, this trip's mob) keeps going. A limit-break party fight the members
    // follow, and a cohort on its mission, are not campLeaderHold.
    if (PChar->PBattlefield == nullptr && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange &&
        !tripMobFight(bot, PChar) && campLeaderHold)
    {
        return false;
    }
    // A job quest or a subjob quest owns this trip. Retargeting it onto a break clears the talk every tick.
    // A plain nation walk, including a pool errand, is still dropped below when this break starts.
    // onMission does not take the slot back while the trip is a limit break.
    if (bot.mission && (bot.mission->job || bot.mission->subjob || bot.mission->af))
    {
        return false;
    }
    if (followLimitParty(bot, packets, PChar, tick))
    {
        return true;
    }
    if (!partyAllows(bot, PChar))
    {
        if (bot.mission && bot.mission->lb)
        {
            dropTrip(bot);
        }
        return false;
    }
    // The planner moved on. The old break must not keep walking, or Maat follows the job just equipped.
    if (bot.goalSteer && bot.goalKind != GoalKind::Limit && bot.goalKind != GoalKind::Maat)
    {
        if (bot.mission && bot.mission->lb)
        {
            dropTrip(bot);
            bot.lbActive = 0;
            bot.lbJob    = 0;
        }
        return false;
    }
    const bool walking = bot.mission && bot.mission->lb;
    if (!walking)
    {
        // The hour block, and the short gap a stop, a backoff, or a piece fetch set. Starting again
        // the next tick reprints the stop and calls seekPlayerItem every tick.
        if (tick < bot.lbBlockUntil)
        {
            return false;
        }
        // The short gap only. A nation failure's long wait is a different step.
        if (bot.lbActive != 0 && bot.missionNext != timer::time_point{} && tick < bot.missionNext && bot.missionNext <= tick + checkGap())
        {
            return false;
        }
    }
    if (!goalLimitRuns(bot))
    {
        return false;
    }

    uint8 number = 0;
    uint8 job    = static_cast<uint8>(PChar->GetMJob());
    if (bot.goalSteer && bot.goalAt != 0xFF && bot.goalAt < bot.goals.size())
    {
        const auto& step = bot.goals[bot.goalAt];
        if (step.kind == GoalKind::Maat)
        {
            number = 5;
        }
        else if (step.kind == GoalKind::Limit)
        {
            number = step.level;
        }
        if (number != 0 && step.job != 0)
        {
            job = step.job;
        }
    }
    if (number == 0 && bot.mission && bot.mission->lb && bot.lbActive != 0)
    {
        number = bot.lbActive;
        if (bot.lbJob != 0)
        {
            job = bot.lbJob;
        }
    }
    if (number == 0 && !bot.goalSteer)
    {
        const auto cap = capNow(PChar);
        const auto lvl = PChar->GetMLevel();
        const auto now = static_cast<uint8>(PChar->GetMJob());
        if (jeunoQuest(PChar, 128) == 1 || (lvl == 50 && cap == 50))
        {
            number = 1;
        }
        else if (jeunoQuest(PChar, 129) == 1 || (lvl >= 51 && cap == 55))
        {
            number = 2;
        }
        else if (jeunoQuest(PChar, 130) == 1 || (lvl >= 56 && cap == 60))
        {
            number = 3;
        }
        else if (jeunoQuest(PChar, 131) == 1 || (lvl >= 61 && cap == 65))
        {
            number = 4;
        }
        else if (now >= 1 && now <= 15 && (jeunoQuest(PChar, 132) == 1 || (lvl >= 66 && cap == 70)))
        {
            number = 5;
            job    = bot.lbJob != 0 ? bot.lbJob : now;
        }
        else if (cardBeyondOn() && levelCap() > 75 && (jeunoQuest(PChar, 133) == 1 || (lvl == 75 && cap == 75)))
        {
            number = 6;
        }
        else if (cardBeyondOn() && levelCap() > 80 && (jeunoQuest(PChar, 134) == 1 || (lvl > 75 && cap == 80 && jeunoQuest(PChar, 133) == 2)))
        {
            number = 7;
        }
        else if (cardBeyondOn() && levelCap() > 85 && (jeunoQuest(PChar, 135) == 1 || (lvl > 80 && cap == 85 && jeunoQuest(PChar, 134) == 2)))
        {
            number = 8;
        }
        else if (cardBeyondOn() && levelCap() > 90 && (jeunoQuest(PChar, 136) == 1 || (lvl > 85 && cap == 90 && jeunoQuest(PChar, 135) == 2)))
        {
            number = 9;
        }
        else if (cardBeyondOn() && levelCap() > 95 && (jeunoQuest(PChar, 137) == 1 || jeunoQuest(PChar, 170) == 1 || (lvl > 90 && cap == 95 && jeunoQuest(PChar, 136) == 2)))
        {
            number = 10;
        }
    }
    if (number < 1 || number > 10)
    {
        return false;
    }

    if (bot.mission && !bot.mission->lb)
    {
        const bool field = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Battlefield);
        const bool plain = bot.mission->act == MissionAct::Walk && !fighting(PChar) && !field;
        if (!plain)
        {
            return false;
        }
        // The trip stays until armLimit, which runs only once this break walks. A return below
        // (quest status, a member on LB2) used to find the slot empty and the mission walk restarted.
    }

    bot.lbJob = job;
    if (static_cast<uint8>(PChar->GetMJob()) != job)
    {
        if (jobChangeWaits(bot, PChar))
        {
            if (bot.mission && bot.mission->lb)
            {
                dropTrip(bot);
            }
            // In a party, out of town, or mid-fight. The hour block would still be running after that clears.
            bot.lbReason     = "job";
            bot.lbBlockUntil = tick + checkGap();
            return false;
        }
        if (!takeJob(bot, job, "limit break"))
        {
            noteLimitStart(bot, number);
            noteLimitBlock(bot, number, "job", tick);
            return false;
        }
    }
    noteLimitStart(bot, number);

    const auto serverCap = settings::get<uint8>("main.MAX_LEVEL");
    static constexpr uint8 kNeedCap[] = { 0, 55, 60, 65, 70, 75, 80, 85, 90, 95, 99 };
    static constexpr uint8 kLifts[]   = { 0, 0, 0, 0, 0, 0, 75, 80, 85, 90, 95 };
    if (serverCap < kNeedCap[number] || (number >= 6 && levelCap() <= kLifts[number]))
    {
        noteLimitBlock(bot, number, "level cap", tick);
        return false;
    }
    if (number >= 6)
    {
        return higherLimit(bot, packets, PChar, tick, number, job);
    }

    const auto status = jeunoQuest(PChar, number == 5 ? 132 : static_cast<uint16>(127 + number));
    const auto level  = PChar->GetMLevel();
    const auto cap    = capNow(PChar);

    // In Defiant Challenge. Level exactly 50, cap exactly 50. Three ??? sets, then the trade.
    if (number == 1)
    {
        if (status == 0)
        {
            if (level != 50 || cap != 50)
            {
                noteLimitBlock(bot, number, "level", tick);
                return false;
            }
            fillMaat(lbSlot(0), 79, 1, "lb1 accept");
            return walkLimit(bot, packets, PChar, tick, 0);
        }
        if (status != 1)
        {
            return false;
        }
        struct Crumb
        {
            uint16      zone;
            uint16      item;
            uint16      ki[3];
            uint32      npc[3];
            float       x[3];
            float       y[3];
            float       z[3];
            const char* name;
        };
        static constexpr Crumb kCrumbs[] = {
            { 197, 1089, { 2137, 2138, 2139 }, { 17584482u, 17584483u, 17584484u }, { -83.391f, 98.081f, 99.326f }, { -8.222f, -38.750f, -0.126f }, { 79.065f, -181.198f, -188.870f }, "exoray mold" },
            { 200, 1090, { 2140, 2141, 2142 }, { 17596842u, 17596843u, 17596844u }, { -13.425f, -50.175f, -137.047f }, { 6.169f, 6.264f, 0.0f }, { 191.669f, 251.669f, 347.502f }, "bomb coal" },
            { 195, 1088, { 2134, 2135, 2136 }, { 17576429u, 17576428u, 17576427u }, { 252.824f, 105.275f, 92.272f }, { -32.0f, -32.0f, -32.0f }, { -64.803f, 92.551f, -64.676f }, "ancient papyrus" },
        };
        const bool oldSchool = settings::get<bool>("main.OLDSCHOOL_G1");
        for (std::size_t i = 0; i < 3; ++i)
        {
            const auto& row = kCrumbs[i];
            if (inventoryCount(PChar, row.item) > 0)
            {
                forgetPiece(bot, row.item);
                continue;
            }
            if (oldSchool)
            {
                const auto piece = needPiece(bot, packets, PChar, tick, number, job, row.item, 1);
                if (!piece.have)
                {
                    return piece.step;
                }
                continue;
            }
            int have    = 0;
            int missing = -1;
            for (int c = 0; c < 3; ++c)
            {
                if (hasKi(PChar, row.ki[c]))
                {
                    ++have;
                }
                else if (missing < 0)
                {
                    missing = c;
                }
            }
            auto* bag = PChar->getStorage(xi::Container::Inventory);
            const auto slots = bag != nullptr ? bag->GetFreeSlotsCount() : 0;
            if ((have >= 2) && slots == 0)
            {
                noteLimitBlock(bot, number, "inventory", tick);
                return false;
            }
            const auto at = missing < 0 ? 0 : missing;
            auto&      fact = lbSlot(1 + i * 3 + static_cast<std::size_t>(at));
            fillClick(fact, row.zone, row.npc[at], row.x[at], row.y[at], row.z[at], row.name);
            return walkLimit(bot, packets, PChar, tick, 1 + i * 3 + static_cast<std::size_t>(at));
        }
        auto& fact = lbSlot(10);
        fillMaat(fact, 81, 0, "lb1 trade");
        fact.items[0]  = 1089;
        fact.counts[0] = 1;
        fact.items[1]  = 1090;
        fact.counts[1] = 1;
        fact.items[2]  = 1088;
        fact.counts[2] = 1;
        fact.nItems    = 3;
        return walkLimit(bot, packets, PChar, tick, 10);
    }

    // Atop the Highest Mountains. Cap 55, level at least 51. Three ??? in Xarcabard.
    if (number == 2)
    {
        if (status == 0)
        {
            if (level < 51 || cap != 55)
            {
                noteLimitBlock(bot, number, "level", tick);
                return false;
            }
            fillMaat(lbSlot(11), 82, 1, "lb2 accept");
            return walkLimit(bot, packets, PChar, tick, 11);
        }
        if (status != 1)
        {
            return false;
        }
        struct Bore
        {
            uint32      mob;
            uint32      npc;
            float       x;
            float       y;
            float       z;
            uint16      ki;
            const char* name;
        };
        static constexpr Bore kBore[] = {
            { 17236204u, 17236312u, 338.797f, -28.185f, 381.323f, 222, "round frigicite" },
            { 17236203u, 17236313u, 578.489f, -8.228f, 300.138f, 223, "square frigicite" },
            { 17236202u, 17236314u, -18.827f, -24.172f, -501.646f, 224, "triangular frigicite" },
        };
        const bool oldSchool = settings::get<bool>("main.OLDSCHOOL_G2");
        for (std::size_t i = 0; i < 3; ++i)
        {
            if (hasKi(PChar, kBore[i].ki))
            {
                continue;
            }
            if (oldSchool)
            {
                // Before the click and before the fight. members.size() is not the party standing at the NM.
                if (!breakParty(PChar))
                {
                    noteLimitBlock(bot, number, "party", tick);
                    return false;
                }
                if (mobAlive(kBore[i].mob) != nullptr)
                {
                    if (PChar->PParty != nullptr && leaderChar(PChar) != PChar)
                    {
                        return false;
                    }
                    const auto camp = spotAt(kBore[i].x, kBore[i].y, kBore[i].z);
                    if (static_cast<uint16>(PChar->getZone()) != 112 || distance(PChar->loc.p, camp) > 20.0f || !partyMateNear(PChar, camp, 30.0f))
                    {
                        return holdLimitCamp(bot, packets, PChar, tick, number, 112, camp);
                    }
                    auto& fact = lbSlot(15 + i);
                    fact.kind  = ms::Kind::Nm;
                    fact.zone  = 112;
                    fact.npc   = kBore[i].mob;
                    fact.x     = kBore[i].x;
                    fact.y     = kBore[i].y;
                    fact.z     = kBore[i].z;
                    fact.name  = kBore[i].name;
                    return walkLimit(bot, packets, PChar, tick, 15 + i);
                }
            }
            auto& fact = lbSlot(12 + i);
            fillClick(fact, 112, kBore[i].npc, kBore[i].x, kBore[i].y, kBore[i].z, kBore[i].name);
            return walkLimit(bot, packets, PChar, tick, 12 + i);
        }
        fillMaat(lbSlot(18), 84, 0, "lb2 done");
        return walkLimit(bot, packets, PChar, tick, 18);
    }

    // Whence Blows the Wind. Cap 60, level at least 56. Three crest ???.
    if (number == 3)
    {
        if (status == 0)
        {
            if (level < 56 || cap != 60)
            {
                noteLimitBlock(bot, number, "level", tick);
                return false;
            }
            fillMaat(lbSlot(19), 85, 1, "lb3 accept");
            return walkLimit(bot, packets, PChar, tick, 19);
        }
        if (status != 1)
        {
            return false;
        }
        struct Crest
        {
            uint16      zone;
            uint32      npc;
            float       x;
            float       y;
            float       z;
            uint16      ki;
            const char* name;
        };
        static constexpr Crest kCrests[] = {
            { 150, 17391852u, 167.836f, -2.066f, -21.340f, 336, "orcish crest" },
            { 148, 17383483u, 259.918f, 39.802f, 79.468f, 337, "quadav crest" },
            { 151, 17396216u, -100.536f, -63.197f, 60.287f, 338, "yagudo crest" },
        };
        for (std::size_t i = 0; i < 3; ++i)
        {
            if (hasKi(PChar, kCrests[i].ki))
            {
                continue;
            }
            auto& fact = lbSlot(20 + i);
            fillClick(fact, kCrests[i].zone, kCrests[i].npc, kCrests[i].x, kCrests[i].y, kCrests[i].z, kCrests[i].name);
            return walkLimit(bot, packets, PChar, tick, 20 + i);
        }
        fillMaat(lbSlot(23), 87, 0, "lb3 done");
        return walkLimit(bot, packets, PChar, tick, 23);
    }

    // Riding on the Clouds. Cap 65, level at least 61. The script picks one NPC in each nation. One Kindred's Seal each.
    if (number == 4)
    {
        if (status == 0)
        {
            if (level < 61 || cap != 65)
            {
                noteLimitBlock(bot, number, "level", tick);
                return false;
            }
            fillMaat(lbSlot(24), 88, 1, "lb4 accept");
            return walkLimit(bot, packets, PChar, tick, 24);
        }
        if (status != 1)
        {
            return false;
        }
        struct Stone
        {
            const char* var;
            uint16      ki;
            const char* name;
        };
        static constexpr Stone kStones[] = {
            { "Quest[3][131]npcSandoria", 467, "scowling stone" },
            { "Quest[3][131]npcBastok", 466, "smiling stone" },
            { "Quest[3][131]npcWindurst", 469, "spirited stone" },
            { "Quest[3][131]npcOtherlands", 468, "somber stone" },
        };
        struct Npc
        {
            uint16 zone;
            uint32 id;
            float  x;
            float  y;
            float  z;
        };
        static constexpr Npc kNpcs[4][8] = {
            {
                { 230, 17719326u, -74.159f, 0.687f, -8.425f },   { 230, 17719322u, -189.033f, -2.949f, 99.154f },
                { 231, 17723517u, -161.845f, 0.0f, 89.975f },    { 231, 17723551u, 35.118f, -0.199f, 60.354f },
                { 232, 17727554u, -19.150f, -8.0f, -129.728f },  { 232, 17727504u, -10.633f, -8.0f, -122.199f },
                { 232, 17727565u, -19.298f, -4.0f, -74.169f },   { 232, 17727508u, 71.360f, -8.102f, -73.724f },
            },
            {
                { 234, 17735718u, 73.458f, -0.047f, 34.724f },    { 235, 17739781u, -317.829f, -15.948f, -177.375f },
                { 235, 17739813u, -90.197f, -4.302f, -108.509f }, { 236, 17743910u, 48.350f, -6.872f, 69.181f },
                { 236, 17743936u, -159.641f, -10.535f, 16.276f }, { 237, 17748013u, 66.865f, -13.999f, -4.562f },
                { 237, 17748012u, -26.263f, -10.0f, -3.596f },    { 237, 17747992u, 59.959f, -16.390f, -42.321f },
            },
            {
                { 238, 17752124u, 132.891f, -5.749f, 162.510f },  { 238, 17752148u, -246.916f, -5.314f, -308.059f },
                { 238, 17752111u, 13.048f, -4.711f, -157.394f },  { 239, 17756193u, -121.688f, -5.500f, 122.428f },
                { 240, 17760344u, -1.299f, -6.0f, 186.699f },     { 241, 17764373u, -9.581f, -2.750f, -26.062f },
                { 241, 17764370u, 109.383f, -4.999f, -25.925f },  { 242, 17768467u, 2.050f, 0.0f, 32.400f },
            },
            {
                { 248, 17793051u, 12.578f, -7.287f, -7.576f },    { 248, 17793063u, 37.940f, -14.558f, 81.159f },
                { 248, 17793049u, 25.606f, -6.558f, 4.254f },     { 248, 17793048u, -17.741f, -7.287f, 11.232f },
                { 249, 17797132u, -37.624f, -16.050f, 75.681f },  { 249, 17797136u, -77.916f, -24.624f, 27.983f },
                { 249, 17797146u, -28.457f, -8.0f, 40.851f },     { 249, 17797151u, -13.545f, -15.880f, 58.618f },
            },
        };
        for (std::size_t i = 0; i < 4; ++i)
        {
            if (hasKi(PChar, kStones[i].ki))
            {
                continue;
            }
            const auto which = PChar->getCharVar(kStones[i].var);
            if (which < 0 || which > 7)
            {
                noteLimitBlock(bot, number, "no path", tick);
                return false;
            }
            if (inventoryCount(PChar, 1127) < 1)
            {
                const auto piece = needPiece(bot, packets, PChar, tick, number, job, 1127, 1);
                if (!piece.have)
                {
                    return piece.step;
                }
            }
            const auto& npc  = kNpcs[i][which];
            const auto  slot = 25 + i * 8 + static_cast<std::size_t>(which);
            auto&       fact = lbSlot(slot);
            fact.kind        = ms::Kind::Npc;
            fact.zone        = npc.zone;
            fact.npc         = npc.id;
            fact.x           = npc.x;
            fact.y           = npc.y;
            fact.z           = npc.z;
            fact.items[0]    = 1127;
            fact.counts[0]   = 1;
            fact.nItems      = 1;
            fact.quiet       = 1;
            fact.name        = kStones[i].name;
            return walkLimit(bot, packets, PChar, tick, slot);
        }
        fillMaat(lbSlot(57), 90, 0, "lb4 done");
        return walkLimit(bot, packets, PChar, tick, 57);
    }

    // Shattering Stars. Old jobs only, level at least 66, cap exactly 70. The battlefield allows one player.
    if (job < 1 || job > 15)
    {
        noteLimitBlock(bot, number, "main job", tick);
        return false;
    }
    if (status == 0)
    {
        if (level < 66 || cap != 70)
        {
            noteLimitBlock(bot, number, "level", tick);
            return false;
        }
        fillMaat(lbSlot(58), 92, 0, "lb5 accept");
        return walkLimit(bot, packets, PChar, tick, 58);
    }
    if (status != 1)
    {
        return false;
    }
    if (PChar->PBattlefield == nullptr && PChar->getCharVar("Quest[3][132]Prog") >= 1)
    {
        fillMaat(lbSlot(75), 93, 0, "lb5 done");
        return walkLimit(bot, packets, PChar, tick, 75);
    }
    const auto  testimony = static_cast<uint16>(1426 + job - 1);
    const auto* circle    = maatCircle(job);
    if (circle == nullptr)
    {
        noteLimitBlock(bot, number, "main job", tick);
        return false;
    }
    if (PChar->PBattlefield == nullptr && PChar->getCharVar("Quest[3][132]Prog") < 1)
    {
        if (testimonyUses(PChar, testimony) >= 3)
        {
            dropTornTestimony(PChar, testimony);
        }
        const auto uses = testimonyUses(PChar, testimony);
        if (uses < 0 || uses >= 3)
        {
            const auto piece = needPiece(bot, packets, PChar, tick, number, job, testimony, 1);
            if (!piece.have)
            {
                return piece.step;
            }
        }
        // Option 1 is the quest teleport. A later trade still offers it while Prog is 0, including after a loss outside.
        // Chamber of Oracles has no parent line, so this option is the move in. goTo would be a grant.
        if (static_cast<uint16>(PChar->getZone()) != circle->zone)
        {
            if (zoning(PChar))
            {
                armLimit(bot);
                return true;
            }
            auto& fact     = lbSlot(59);
            fillMaat(fact, 64, 1, "lb5 testimony");
            fact.items[0]  = testimony;
            fact.counts[0] = 1;
            fact.nItems    = 1;
            return walkLimit(bot, packets, PChar, tick, 59);
        }
    }
    auto& fact   = lbSlot(59 + job);
    fact.kind    = ms::Kind::Bcnm;
    fact.nation  = 255;
    fact.mission = job;
    fact.zone    = circle->zone;
    fact.npc     = circle->entry;
    fact.x       = circle->ex;
    fact.y       = circle->ey;
    fact.z       = circle->ez;
    fact.items[0]  = testimony;
    fact.counts[0] = 1;
    fact.nItems    = 1;
    fact.name      = "maat";
    return walkLimit(bot, packets, PChar, tick, 59 + job);
}

} // namespace

auto questGroupWouldInvite(const Bot& bot, const CCharEntity* PChar, const timer::time_point tick, const bool loadFoot) -> bool
{
    return groupWouldInviteNow(bot, PChar, tick, loadFoot);
}

void reopenMissionAfterGrant(Bot& bot, const timer::time_point tick)
{
    reopenStep(bot, tick);
}

auto onLimitBreak(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool campLeaderHold) -> bool
{
    if (!limitBreaksOn())
    {
        return false;
    }
    return limitBreak(bot, packets, PChar, withRealPlayer, tick, campLeaderHold);
}

void dropMissionTrip(Bot& bot)
{
    dropTrip(bot);
}

// S415 R52: errand deaths per bot by zone, for errandDeathZone.
// S415 R52c (agy R52 #3): every zone keeps its own deaths (questgroup::ZoneDeaths); one book per bot used to start over
// on a death in another zone, so a transit-zone death opened the warp back into the killer zone.
static auto deathZones() -> std::map<uint32, questgroup::ZoneDeaths>&
{
    static std::map<uint32, questgroup::ZoneDeaths> rows;
    return rows;
}

auto errandDeathZone(const uint32 charId, const xi::ZoneId zone, const timer::time_point tick) -> bool
{
    const auto it = deathZones().find(charId);
    if (it == deathZones().end())
    {
        return false;
    }
    return it->second.count(static_cast<uint16>(zone), msOf(tick), questgroup::kDeathWindowMs) >= questgroup::kDeathZoneLimit;
}

// S415 R52 (5, bug fix, no switch): a bot homepointing while it holds an errand trip. Solo, the trip's rest-of-trip
// instant fallback (gFallback rest, kept per trip) is dropped, so the trip walks back instead of travel()ing the dead
// bot straight back to the mob that killed it (Vushili: homepointed, in Outer Horutoto 1-5 s later, 1010 times).
// Any trip: kDeathLimit deaths on the same step inside an hour back that runner off kDeathBackoffMs, logged once.
// S415 R52c (review 7, agy R52 #3): the Gobbiebag and hourglass errands are recorded too (they route as "bag" /
// "hourglass", take the same rest-of-trip fallback and, with UNBLOCK_GRANTS, the same warp); their guard backs off
// bagNext / hourglassNext and drops the errand. A nation guard's backoff is kept by a gate that opens (questDeathHold).
auto errandHoldSlot(Bot& bot, uint8 kind) -> timer::time_point&;
void clearErrandGate(Bot& bot);

void noteErrandDeath(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr || (!bot.mission && !bot.bag && !bot.hourglass))
    {
        return;
    }
    if (bot.mission && bot.questAttempt != 0)
    {
        noteQuestGroupEnd(bot, questgroup::GroupEnd::Lost, "died");
    }
    // 0 nation, 1 subjob, 2 job, 3 limit break, 4 Gobbiebag, 5 hourglass, 6 artifact quest (Grok AF1: backs off afNext)
    uint8  kind = 0;
    uint16 step = 0;
    if (bot.mission)
    {
        const auto& trip = *bot.mission;
        kind             = trip.af ? 6 : trip.lb ? 3 : trip.job ? 2 : trip.subjob ? 1 : 0;
        step             = trip.fact;
    }
    else
    {
        kind = bot.bag ? 4 : 5;
    }
    static std::map<uint32, questgroup::DeathBook> books;
    const auto ms = msOf(tick);
    if (PChar->loc.zone != nullptr)
    {
        deathZones()[bot.charId].note(static_cast<uint16>(PChar->getZone()), ms, questgroup::kDeathWindowMs);
    }
    const int n = questgroup::noteDeath(books[bot.charId], kind, step, ms);
    if (n >= questgroup::kDeathLimit)
    {
        static constexpr const char* kWords[] = { "mission", "subjob quest", "job quest", "limit break", "Gobbiebag", "hourglass", "artifact quest" };
        const bool                    inParty   = PChar->PParty != nullptr;
        const bool                    levelWait = !inParty;
        timer::time_point             until     = tick + std::chrono::milliseconds(questgroup::errandBackoffMs(inParty));
        if (levelWait)
        {
            if (questgroup::gateReplaces(bot.errandGateKind, bot.errandGateLevel != 0, kind))
            {
                clearErrandGate(bot);
            }
            int reachable = static_cast<int>(levelCap());
            const int ownCap = static_cast<int>(capNow(PChar));
            if (ownCap < reachable)
            {
                reachable = ownCap;
            }
            const int  level     = static_cast<int>(PChar->GetMLevel());
            const bool waitLevel = questgroup::deathGateWaitLevel(kind, level, reachable);
            bot.errandGateArmed  = tick;
            bot.errandGateLevel  = static_cast<uint8>(level);
            bot.errandGateKind   = kind;
            bot.errandGateUntil  = until;
            if (!waitLevel)
            {
                ShowInfoFmt("bots: {} quest death guard: died {} times on its {} step in 1 h: waits for a party", bot.name, n, kWords[kind]);
            }
            else
            {
                ShowInfoFmt("bots: {} quest death guard: died {} times on its {} step in 1 h: waits for level {} or a party", bot.name, n, kWords[kind],
                            level + 1);
            }
        }
        else
        {
            if (bot.errandGateLevel != 0 && bot.errandGateKind == kind)
            {
                clearErrandGate(bot);
            }
            ShowInfoFmt("bots: {} quest death guard: died {} times on its {} step in 1 h: backs off 2 h", bot.name, n, kWords[kind]);
        }
        {
            std::string key;
            if (bot.mission)
            {
                key = rescueStepKey(bot);
            }
            else if (kind == 4)
            {
                key = "errand:Gobbiebag:0";
            }
            else
            {
                key = kind == 5 ? "errand:hourglass:0" : fmt::format("errand:{}:{}", kWords[kind], step);
            }
            noteRescueStuck(bot, std::move(key), fmt::format("quest death guard: died {} times on its {} step", n, kWords[kind]), false);
        }
        books.erase(bot.charId);
        if (kind == 4)
        {
            if (levelWait)
            {
                bot.bagNext = until;
            }
            else
            {
                bot.bagNext = partyready::extendTo(bot.bagNext, until);
            }
            if (levelWait)
            {
                bot.errandGateUntil = bot.bagNext;
            }
            dropBagErrand(bot);
            return;
        }
        if (kind == 5)
        {
            if (levelWait)
            {
                bot.hourglassNext = until;
            }
            else
            {
                bot.hourglassNext = partyready::extendTo(bot.hourglassNext, until);
            }
            if (levelWait)
            {
                bot.errandGateUntil = bot.hourglassNext;
            }
            dropHourglassErrand(bot);
            return;
        }
        // Grok AF1: an artifact trip waits on afNext only; missionNext would hold the nation walk.
        // The death guard is stored on its own clock. releaseAfWait must not treat its last 40 minutes as a ladder.
        if (kind == 6)
        {
            const uint8 deathJob = bot.afHoldJob != 0 ? bot.afHoldJob : bot.afJob;
            bot.afDeathJob       = deathJob;
            bot.afDeathUntil     = until;
            if (bot.afHoldJob == deathJob || bot.afHoldJob == 0)
            {
                bot.afLadder = false;
            }
            if (bot.afParkJob == deathJob)
            {
                bot.afParkLadder = false;
            }
        }
        auto& slot = errandHoldSlot(bot, kind);
        if (levelWait)
        {
            slot = until;
        }
        else
        {
            slot = partyready::extendTo(slot, until);
        }
        if (kind == 0 && !levelWait)
        {
            questDeathHold()[bot.charId] = until;
        }
        if (kind == 3)
        {
            if (levelWait)
            {
                bot.lbBlockUntil = until;
            }
            else
            {
                bot.lbBlockUntil = partyready::extendTo(bot.lbBlockUntil, until);
            }
        }
        if (levelWait)
        {
            bot.errandGateUntil = slot;
            // reopenStep clears missionNext unless questDeathHold is still in the future. The level wait is that hold.
            if (kind == 0)
            {
                questDeathHold()[bot.charId] = slot;
            }
            if (kind == 6)
            {
                bot.afDeathUntil = slot;
            }
            if (kind == 3)
            {
                bot.lbBlockUntil = slot;
            }
        }
        dropTrip(bot);
        return;
    }
    if (PChar->PParty == nullptr)
    {
        // soloDeathHardEnd: whoever holds the walk. Bag and hourglass do not go through dropBagErrand
        // on this path, so an owner-aware mission end left the walk and its fallback through the homepoint.
        endRoute(bot.charId);
    }
}

auto errandHoldSlot(Bot& bot, const uint8 kind) -> timer::time_point&
{
    if (kind == 6)
    {
        return bot.afNext;
    }
    if (kind == 5)
    {
        return bot.hourglassNext;
    }
    if (kind == 4)
    {
        return bot.bagNext;
    }
    if (kind == 1)
    {
        return bot.subjobNext;
    }
    if (kind == 2)
    {
        return bot.jobNext;
    }
    return bot.missionNext;
}

void clearErrandGate(Bot& bot)
{
    if (bot.errandGateLevel == 0)
    {
        return;
    }
    auto& slot = errandHoldSlot(bot, bot.errandGateKind);
    if (bot.errandGateUntil != timer::time_point{} && slot == bot.errandGateUntil)
    {
        slot = {};
    }
    if (bot.errandGateKind == 3 && bot.lbBlockUntil == bot.errandGateUntil)
    {
        bot.lbBlockUntil = {};
    }
    if (bot.errandGateKind == 6 && bot.afDeathUntil == bot.errandGateUntil)
    {
        bot.afDeathUntil = {};
        bot.afDeathJob   = 0;
    }
    if (bot.errandGateKind == 0)
    {
        questDeathHold().erase(bot.charId);
    }
    bot.errandGateLevel = 0;
    bot.errandGateKind  = 0xFF;
    bot.errandGateUntil = {};
    bot.errandGateArmed = {};
}

// SUBJOB_FARM_SAFE. The death-guard clocks for the zone the bot is bailing out of, without waiting for three deaths.
// The zone is stamped to the warp limit (errandDeathZone). The step uses the level gate when that switch is on,
// and the 2 hour backoff when it is not. A gate already held still drops the trip, so the hunt stops.
void holdErrandForZone(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || (!bot.mission && !bot.bag && !bot.hourglass))
    {
        return;
    }
    // A nation mission is never dropped from the no-MP bail. Job, subjob, limit-break and artifact trips are not this.
    const bool nation = bot.mission && !bot.mission->subjob && !bot.mission->job && !bot.mission->lb && !bot.mission->af;
    if (nation)
    {
        return;
    }
    const auto zone  = static_cast<uint16>(PChar->getZone());
    const auto ms    = msOf(tick);
    auto&      book  = deathZones()[bot.charId];
    const int  limit = questgroup::kDeathZoneLimit;
    for (int guard = 0; guard < limit && book.count(zone, ms, questgroup::kDeathWindowMs) < questgroup::kDeathZoneLimit; ++guard)
    {
        book.note(zone, ms, questgroup::kDeathWindowMs);
    }
    if (bot.errandGateLevel != 0)
    {
        // The gate is already held. The trip still has to drop, or the bot keeps hunting this zone.
        if (!bot.mission && bot.bag)
        {
            dropBagErrand(bot);
            return;
        }
        if (!bot.mission && bot.hourglass)
        {
            dropHourglassErrand(bot);
            return;
        }
        dropTrip(bot);
        return;
    }

    uint8 kind = 0;
    if (bot.mission)
    {
        const auto& trip = *bot.mission;
        if (trip.af)
        {
            kind = 6;
        }
        else if (trip.lb)
        {
            kind = 3;
        }
        else if (trip.job)
        {
            kind = 2;
        }
        else if (trip.subjob)
        {
            kind = 1;
        }
    }
    else if (bot.bag)
    {
        kind = 4;
    }
    else
    {
        kind = 5;
    }

    const bool inParty   = PChar->PParty != nullptr;
    const bool levelWait = !inParty;
    auto       until     = tick + std::chrono::milliseconds(questgroup::errandBackoffMs(inParty));
    const auto zoneText  = prettyName(PChar->loc.zone->getName());
    if (levelWait)
    {
        if (questgroup::gateReplaces(bot.errandGateKind, bot.errandGateLevel != 0, kind))
        {
            clearErrandGate(bot);
        }
        int reachable = static_cast<int>(levelCap());
        const int ownCap = static_cast<int>(capNow(PChar));
        if (ownCap < reachable)
        {
            reachable = ownCap;
        }
        const int  level     = static_cast<int>(PChar->GetMLevel());
        const bool waitLevel = questgroup::deathGateWaitLevel(kind, level, reachable);
        bot.errandGateArmed  = tick;
        bot.errandGateLevel  = static_cast<uint8>(level);
        bot.errandGateKind   = kind;
        bot.errandGateUntil  = until;
        if (!waitLevel)
        {
            ShowInfoFmt("bots: {} no-MP bail holds {}: waits for a party", bot.name, zoneText);
        }
        else
        {
            ShowInfoFmt("bots: {} no-MP bail holds {}: waits for level {} or a party", bot.name, zoneText, level + 1);
        }
    }
    else
    {
        if (bot.errandGateLevel != 0 && bot.errandGateKind == kind)
        {
            clearErrandGate(bot);
        }
        ShowInfoFmt("bots: {} no-MP bail holds {}: backs off 2 h", bot.name, zoneText);
    }

    if (kind == 4)
    {
        if (levelWait)
        {
            bot.bagNext = until;
        }
        else
        {
            bot.bagNext = partyready::extendTo(bot.bagNext, until);
        }
        if (levelWait)
        {
            bot.errandGateUntil = bot.bagNext;
        }
        dropBagErrand(bot);
        return;
    }
    if (kind == 5)
    {
        if (levelWait)
        {
            bot.hourglassNext = until;
        }
        else
        {
            bot.hourglassNext = partyready::extendTo(bot.hourglassNext, until);
        }
        if (levelWait)
        {
            bot.errandGateUntil = bot.hourglassNext;
        }
        dropHourglassErrand(bot);
        return;
    }
    if (kind == 6)
    {
        uint8 deathJob = bot.afJob;
        if (bot.afHoldJob != 0)
        {
            deathJob = bot.afHoldJob;
        }
        bot.afDeathJob   = deathJob;
        bot.afDeathUntil = until;
        if (bot.afHoldJob == deathJob || bot.afHoldJob == 0)
        {
            bot.afLadder = false;
        }
        if (bot.afParkJob == deathJob)
        {
            bot.afParkLadder = false;
        }
    }
    auto& slot = errandHoldSlot(bot, kind);
    if (levelWait)
    {
        slot = until;
    }
    else
    {
        slot = partyready::extendTo(slot, until);
    }
    if (kind == 0 && !levelWait)
    {
        questDeathHold()[bot.charId] = until;
    }
    if (kind == 3)
    {
        if (levelWait)
        {
            bot.lbBlockUntil = until;
        }
        else
        {
            bot.lbBlockUntil = partyready::extendTo(bot.lbBlockUntil, until);
        }
    }
    if (levelWait)
    {
        bot.errandGateUntil = slot;
        if (kind == 0)
        {
            questDeathHold()[bot.charId] = slot;
        }
        if (kind == 6)
        {
            bot.afDeathUntil = slot;
        }
        if (kind == 3)
        {
            bot.lbBlockUntil = slot;
        }
    }
    dropTrip(bot);
}

// While the hold stands, the errand clock stays at the 24 h wall (a later short backoff must
// not restart the step). A level gained, a party, or the wall clears that clock once.
void tendErrandLevelGate(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (bot.errandGateLevel == 0 || PChar == nullptr)
    {
        return;
    }
    if (bot.errandGateArmed == timer::time_point{})
    {
        bot.errandGateArmed = tick;
    }
    const int  level = static_cast<int>(PChar->GetMLevel());
    int        reachable = static_cast<int>(levelCap());
    const int  ownCap    = static_cast<int>(capNow(PChar));
    if (ownCap < reachable)
    {
        reachable = ownCap;
    }
    const bool waitLevel = questgroup::deathGateWaitLevel(bot.errandGateKind, level, reachable);
    const bool party     = PChar->PParty != nullptr;
    const auto armedMs   = partyLocalMs(bot.errandGateArmed);
    const auto nowMs     = partyLocalMs(tick);
    const bool holds     = questgroup::deathLevelHolds(static_cast<int>(bot.errandGateLevel), level, party, waitLevel, armedMs, nowMs);
    if (!holds)
    {
        const bool wall = !party && armedMs > 0 && nowMs >= armedMs + questgroup::kLevelGateMaxMs;
        clearErrandGate(bot);
        if (party)
        {
            ShowInfoFmt("bots: {} quest death guard lifts: in a party", bot.name);
        }
        else if (wall)
        {
            ShowInfoFmt("bots: {} quest death guard lifts: 24 h", bot.name);
        }
        else
        {
            ShowInfoFmt("bots: {} quest death guard lifts: level {}", bot.name, level);
        }
        return;
    }
    const auto wall = bot.errandGateArmed + std::chrono::milliseconds(questgroup::kLevelGateMaxMs);
    auto&      slot = errandHoldSlot(bot, bot.errandGateKind);
    if (slot != wall)
    {
        slot                = wall;
        bot.errandGateUntil = wall;
    }
    if (bot.errandGateKind == 3 && bot.lbBlockUntil != wall)
    {
        bot.lbBlockUntil = wall;
    }
    if (bot.errandGateKind == 6 && bot.afDeathUntil != wall)
    {
        bot.afDeathUntil = wall;
    }
    if (bot.errandGateKind == 0)
    {
        questDeathHold()[bot.charId] = slot;
    }
}

auto walkMissionFact(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const ms::Fact& fact) -> bool
{
    const std::vector<Peer> peers;
    return runFact(bot, packets, PChar, tick, fact, peers);
}

auto missionHoldsEntry(CCharEntity* PChar) -> bool
{
    return holdsEntry(PChar);
}

// Job fact indexes for ju::kSteps start at 1000. A wounds step is Chocobo's Wounds, not Save My Son.
auto woundsTrip(const Bot& bot) -> bool
{
    if (!bot.mission || !bot.mission->job || bot.mission->fact < 1000)
    {
        return false;
    }
    const auto at = static_cast<std::size_t>(bot.mission->fact - 1000);
    if (at >= std::size(ju::kSteps))
    {
        return false;
    }
    const auto* name = ju::kSteps[at].name;
    return ju::kSteps[at].quest == 4 && name != nullptr && std::string_view(name).find("wounds") == 0;
}

struct LicencePace
{
    timer::time_point hold{};
    timer::time_point progressAt{};
    timer::time_point progressCheck{};
    float             progressDist{};
    bool              progressOn{};
};

auto licencePace(const uint32 id) -> LicencePace&
{
    static std::map<uint32, LicencePace> rows;
    return rows[id];
}

// jobNext is the unlock runner. The licence walk ignores that clock, so a grass hold sets this one too.
void noteGrassHour(Bot& bot, const timer::time_point tick)
{
    const auto until = tick + std::chrono::hours(1);
    if (bot.jobNext < until)
    {
        bot.jobNext = until;
    }
    auto& pace = licencePace(bot.charId);
    if (pace.hold < until)
    {
        pace.hold = until;
    }
}

void clearGrassAsk(const uint32 id)
{
    eraseGrassAsk(id);
    // The hour a failed farm set on the licence walk is per session too: a relog starts it fresh.
    licencePace(id).hold = {};
}

// JOBQUEST_NOPATH_FIX: a stopped licence walk waits here, not on jobNext. Never shortens a longer hold.
void holdLicence(const uint32 id, const timer::time_point until)
{
    auto& pace = licencePace(id);
    if (pace.hold < until)
    {
        pace.hold = until;
    }
}

auto licenceStalled(const uint32 id, CCharEntity* PChar, const position_t& standAt, const timer::time_point tick) -> bool
{
    auto& row  = licencePace(id);
    const auto wait = std::chrono::seconds(moveFallbackSeconds() > 0 ? moveFallbackSeconds() : 60);
    if (!row.progressOn)
    {
        row.progressOn    = true;
        row.progressAt    = tick;
        row.progressCheck = tick;
        row.progressDist  = distance(PChar->loc.p, standAt, true);
        return false;
    }
    if (tick - row.progressCheck < std::chrono::seconds(1))
    {
        return false;
    }
    row.progressCheck = tick;
    const auto dist   = distance(PChar->loc.p, standAt, true);
    if (dist <= 5.0f || row.progressDist - dist >= 5.0f)
    {
        row.progressAt   = tick;
        row.progressDist = dist;
        return false;
    }
    return tick - row.progressAt >= wait;
}

void licenceGiveUp(Bot& bot, const uint32 id, const timer::time_point tick)
{
    auto& row       = licencePace(id);
    row.hold        = tick + std::chrono::minutes(10);
    row.progressOn  = false;
    if (woundsTrip(bot))
    {
        dropTrip(bot);
    }
}

void holdWoundsTrip(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const bool licenceOnly)
{
    const auto window = std::chrono::minutes(static_cast<std::chrono::minutes::rep>(moveHopMinutes()));
    auto& pace        = licencePace(PChar->id);
    pace.hold         = tick + window;
    pace.progressOn   = false;
    if (woundsTrip(bot))
    {
        dropTrip(bot);
    }
    // The licence walk reads pace.hold. A beastmaster unlock does not, so it uses the same window.
    if (!licenceOnly && bot.jobNext < tick + window)
    {
        bot.jobNext = tick + window;
    }
}

auto onChocoboLicence(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool campLeaderHold) -> bool
{
    if (!moveServicesOn() || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    const bool licensed = charutils::hasKeyItem(PChar, xi::KeyItem::ChocoboLicense);
    const bool done     = charutils::getQuestStatus(PChar, 3, 4) == 2;
    if (licensed || done)
    {
        if (licensed && chocoboWanted(PChar->id))
        {
            ShowInfoFmt("bots: {} earns a chocobo licence", PChar->getName());
            clearChocoboWant(PChar->id);
        }
        else if (done && chocoboWanted(PChar->id))
        {
            clearChocoboWant(PChar->id);
        }
        if (woundsTrip(bot))
        {
            dropTrip(bot);
        }
        return false;
    }
    if (!chocoboWanted(PChar->id) || PChar->GetMLevel() < 20 || withRealPlayer || bot.hourglass)
    {
        return false;
    }
    if (charutils::hasKeyItem(PChar, xi::KeyItem::GladiatorialWritOfSummons))
    {
        return false;
    }
    if (bot.mission && (bot.mission->subjob || bot.mission->lb))
    {
        return false;
    }
    // licenceOnly used to skip the citizen and bag gates, and to take over a nation or job trip.
    if (bot.citizen || bot.bag)
    {
        if (woundsTrip(bot))
        {
            dropTrip(bot);
        }
        return false;
    }
    if (bot.mission && !woundsTrip(bot))
    {
        return false;
    }
    // MISSION_TURNIN_FIRST: a held nation turn-in goes first; a licence trip or grass farm already running is not this.
    if (turninFirst(bot, PChar, withRealPlayer, tick, campLeaderHold))
    {
        return false;
    }
    // The feed days are a wait in Upper Jeuno. A pool bot in a pool party does not stand there while the party
    // waits for it at the meet; the quest status and timer are on the character, so it carries on after the party.
    if (poolErrandBot(bot) && !endgameBot(bot) && PChar->PParty != nullptr && PChar->PParty->members.size() > 1 &&
        PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange && !PChar->isInEvent())
    {
        if (woundsTrip(bot))
        {
            ShowInfoFmt("bots: {} sets the chocobo licence aside for the party", bot.name);
            dropTrip(bot);
        }
        return false;
    }
    if (const auto& pace = licencePace(PChar->id); pace.hold != timer::time_point{} && tick < pace.hold)
    {
        return false;
    }
    // The stock feed gap is 45 seconds. The era module waits one Vana'diel day. Either way this is a clock, not a trade.
    if (charutils::getQuestStatus(PChar, 3, 4) == 1 && woundsWaiting(PChar->getCharVar("Quest[3][4]Timer")))
    {
        if (PChar->getZone() != static_cast<xi::ZoneId>(244))
        {
            if (routeHopHeld(PChar->id, PChar->getZone(), static_cast<xi::ZoneId>(244), tick))
            {
                return false;
            }
            return routeToZone(PChar, static_cast<xi::ZoneId>(244), tick, "mission", &bot, &packets) != RouteMove::Failed;
        }
        position_t standAt{};
        standAt.x = -61.257f;
        standAt.y = 8.199f;
        standAt.z = 92.925f;
        if (distance(PChar->loc.p, standAt) > 6.0f)
        {
            if (licenceStalled(PChar->id, PChar, standAt, tick))
            {
                licenceGiveUp(bot, PChar->id, tick);
                return false;
            }
            const auto goal = guardWalk(PChar, standAt, 4.0f, tick, "mission");
            if (goal.take == WalkTake::Stop)
            {
                licenceGiveUp(bot, PChar->id, tick);
                return false;
            }
            moveToward(PChar, goal.point, goal.stop, tick);
            return true;
        }
        licencePace(PChar->id).progressOn = false;
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return true;
    }
    return jobUnlock(bot, packets, PChar, withRealPlayer, tick, true, campLeaderHold);
}

auto onOutpostSupply(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick) -> bool
{
    if (!moveServicesOn() || PChar == nullptr || PChar->loc.zone == nullptr || withRealPlayer || bot.hourglass)
    {
        if (PChar != nullptr)
        {
            clearSupplyRun(PChar->id);
        }
        return false;
    }
    if (outpostWanted(PChar->id) == 0xFF)
    {
        clearSupplyRun(PChar->id);
        return false;
    }
    // A nation trip keeps the road. The want stays until that trip is done. The armed option does not.
    if (bot.mission)
    {
        clearSupplyRun(PChar->id);
        return false;
    }
    if (chocoboWanted(PChar->id) && !charutils::hasKeyItem(PChar, xi::KeyItem::ChocoboLicense))
    {
        clearSupplyRun(PChar->id);
        return false;
    }
    return routeSupply(PChar, &bot, &packets, tick) == RouteMove::Moving;
}

auto onJobUnlock(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool campLeaderHold) -> bool
{
    return jobUnlock(bot, packets, PChar, withRealPlayer, tick, false, campLeaderHold);
}

auto subjobQuestStep(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool campLeaderHold) -> bool
{
    return subjobWalk(bot, packets, PChar, withRealPlayer, tick, campLeaderHold);
}

void noteSubjobTell(Bot& bot, const uint8 kind, const std::string& from, const std::string& text)
{
    // Shout or tell, and helpers or an open ask, before the skip list. A listed sender is not stored.
    const bool tell = isTell(kind);
    if (askskip::noteGate(isShout(kind), tell, subjobHelpersOn(), bot.subjobAskPlayer != 0) == askskip::NoteGate::Ignore)
    {
        return;
    }
    if (askSkip(from))
    {
        return;
    }
    subhelpNoteHeard(bot, kind, from, text);
    if (bot.subjobAskPlayer == 0 || bot.subjobAskName.empty() || !tell || from != bot.subjobAskName)
    {
        return;
    }
    bot.subjobAskHeard = text;
}

void subjobOnLogout(Bot& bot)
{
    closeSubjobAsk(bot);
    subhelpForget(bot.charId);
    // JOBQUEST_NOPATH_FIX: the no-path ladder starts again next session. The 6 h park stays.
    jobnopath::forget(jobNopathBook(), bot.charId);
}

auto jobUnlockParked(const Bot& bot, const uint8 job, const timer::time_point tick, std::string* what) -> timer::time_point
{
    if (!jobquestNopathFixOn())
    {
        return {};
    }
    const auto nowMs = jobNopathMs(tick);
    const auto until = jobnopath::parkedUntilMs(jobNopathBook(), bot.charId, job, nowMs);
    if (until == 0)
    {
        return {};
    }
    if (what != nullptr)
    {
        *what = jobNopathBook().bots[bot.charId].parkWhat;
    }
    return tick + std::chrono::milliseconds(until - nowMs);
}

// Once per character, when the party is on a Beadeaux step and this character's own next step is one too.
// The flag sits on the bot, so a rebuilt trip (party change, event area) does not print the line again.
// The list is whichever of the three door key items that character is missing.
void noteBeadeaux(Bot& bot, CCharEntity* PChar, const std::vector<Peer>& peers, const ms::Fact* step)
{
    if (bot.beadeauxLogged || !bot.mission || PChar == nullptr || step == nullptr || step->gate < 8 || step->gate > 10)
    {
        return;
    }
    const ms::Fact* own = nullptr;
    for (const auto& peer : peers)
    {
        if (peer.bot == &bot)
        {
            own = peer.fact;
        }
    }
    if (own == nullptr || own->gate < 8 || own->gate > 10)
    {
        return;
    }
    const auto missing = missingDoorKeys(PChar);
    if (missing.empty())
    {
        return;
    }
    bot.beadeauxLogged = true;
    ShowInfoFmt("bots: {} starts the Beadeaux quests (missing {})", bot.name, missing);
}

// S415 R29 (7): split mode: the party has more members (LoadPartySize, every process) than this process lists. Cached per
// party for 30 s (LoadPartySize is a database query).
auto missionRemoteUnseen(const CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || !splitMode())
    {
        return false;
    }
    struct Seen
    {
        timer::time_point at{};
        uint32            size{};
    };
    static std::map<uint32, Seen> seen;
    const auto partyId = PChar->PParty->GetPartyID();
    auto&      row     = seen[partyId];
    if (row.at == timer::time_point{} || tick < row.at || tick - row.at >= std::chrono::seconds(30))
    {
        row.at   = tick;
        row.size = PChar->PParty->LoadPartySize();
    }
    if (seen.size() > 2048)
    {
        std::erase_if(seen, [&](const auto& one) { return tick - one.second.at > std::chrono::minutes(5); });
    }
    return row.size > static_cast<uint32>(PChar->PParty->members.size());
}

// The typed-trip drop line, once per bot for this hold. think clears it when the hold is off, so the next party logs.
auto typedDropSaid() -> std::set<uint32>&
{
    static std::set<uint32> said;
    return said;
}

// "holds its mission trip", once per bot until the hold is off. A login clears it with the hold memory.
auto missionHeldSaid() -> std::set<uint32>&
{
    static std::set<uint32> said;
    return said;
}

void clearLeaderDropLog(const uint32 charId)
{
    typedDropSaid().erase(charId);
}

// Another member is still on this party: listed here, or still on the party id while they zone.
auto partyMateAccounted(const CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    if (PChar->PParty->members.size() >= 2)
    {
        return true;
    }
    return partyAway(PChar, tick).size > static_cast<uint32>(PChar->PParty->members.size());
}

// The quest-group mark is read only while it is still this party on this fact. think calls this before the hold.
void settleQuestGroup(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!bot.questGrouped)
    {
        return;
    }
    partyready::QuestMarkFacts mark;
    mark.marked      = true;
    mark.markParty   = bot.questGroupParty;
    mark.missionsOn  = missionsOn();
    mark.poolErrands = poolErrandBot(bot);
    mark.questGroups = questGroupsOn();
    mark.typedTrip   = bot.mission && (bot.mission->job || bot.mission->subjob || bot.mission->lb || bot.mission->af);
    mark.tripSet     = bot.mission.has_value() && !mark.typedTrip;
    mark.selfZoning  = PChar != nullptr && (PChar->status == xi::Status::Disappear || PChar->requestedZoneChange);
    if (PChar != nullptr && PChar->PParty != nullptr)
    {
        mark.inParty = true;
        mark.partyId = PChar->PParty->GetPartyID();
        const bool listed = PChar->PParty->members.size() >= 2;
        // A full vector drops the short-party cache. A short one counts a mate still on the party id.
        mark.partyTogether = listed || partyAway(PChar, tick).size > static_cast<uint32>(PChar->PParty->members.size());
        if (mark.partyId != mark.markParty && mark.markParty != 0)
        {
            for (const auto* member : PChar->PParty->members)
            {
                if (member != nullptr && member->id == mark.markParty)
                {
                    mark.handoverSame = true;
                    break;
                }
            }
            if (!mark.handoverSame && partyRowIdRecent(mark.markParty) == mark.partyId)
            {
                mark.handoverSame = true;
            }
        }
    }
    if (!mark.tripSet && !mark.selfZoning && PChar != nullptr)
    {
        const auto* step = nextFact(PChar, nationId(PChar));
        mark.factMatches = step != nullptr && factIndex(step) == bot.questGroupFact;
    }
    else
    {
        mark.factMatches = true;
    }
    if (partyready::questMarkLive(mark))
    {
        if (mark.handoverSame && mark.partyId != 0)
        {
            bot.questGroupParty = mark.partyId;
        }
        return;
    }
    bot.questGrouped    = false;
    bot.questGroupFact  = 0xFFFF;
    bot.questGroupParty = 0;
}

// bot_ai.cpp, outside its anonymous namespace. Sky, Sea, and classic Dynamis.
auto eventZone(const xi::ZoneId zone) -> bool;

namespace
{

// The pure memory plus the tick it was written, so a second call this tick cannot advance it.
struct LeaderHoldRow
{
    partyready::LeaderHoldMemory mem{};
    timer::time_point            at{};
    partyready::LeaderHoldView   view{};
};

auto leaderHoldMemory() -> std::map<uint32, LeaderHoldRow>&
{
    static std::map<uint32, LeaderHoldRow> rows;
    return rows;
}

} // namespace

void forgetLeaderHold(const uint32 charId)
{
    leaderHoldMemory().erase(charId);
    missionHeldSaid().erase(charId);
}

// One update per bot per tick, from this function only. A second call this tick returns the
// first view, so the stick count cannot advance twice. The hold and the reason come from decideLeaderHold.
auto leaderHoldView(const Bot& bot, CCharEntity* PChar, const bool realParty, const timer::time_point tick) -> partyready::LeaderHoldView
{
    partyready::LeaderHoldWorld w;
    w.partyLocal = partyLocalFirstOn();
    if (!w.partyLocal)
    {
        leaderHoldMemory().erase(bot.charId);
    }
    else if (const auto remembered = leaderHoldMemory().find(bot.charId); remembered != leaderHoldMemory().end())
    {
        if (remembered->second.at == tick)
        {
            return remembered->second.view;
        }
        w.wasHeld    = remembered->second.mem.wasHeld;
        w.wasLeader  = remembered->second.mem.wasLeader;
        w.clearTicks = remembered->second.mem.clearTicks;
    }
    if (w.partyLocal && PChar != nullptr && PChar->PParty != nullptr)
    {
        w.party    = true;
        w.leads    = PChar->PParty->GetLeader() == PChar;
        w.listed    = static_cast<int>(PChar->PParty->members.size());
        w.accounted = w.listed;
        // Listed or not: partyAway drops a short cache once the vector is full, and reads the
        // party id only while someone is off the vector.
        const auto away = partyAway(PChar, tick);
        if (w.listed < 2 && away.size > static_cast<uint32>(w.listed))
        {
            w.accounted = static_cast<int>(away.size);
        }
        const auto* rec    = recruitFor(PChar);
        const Bot*  rowBot = &bot;
        if (!w.leads)
        {
            if (const auto* lead = PChar->PParty->GetLeader(); lead != nullptr && lead != PChar)
            {
                if (const auto* other = missionBot(lead->id))
                {
                    rowBot = other;
                }
            }
        }
        w.recruit       = rec != nullptr && !rec->farm;
        w.recruitOnTrip = rec != nullptr && rec->onTrip;
        // The row's leader, not the caller: a pool member of a cohort party is not the one on the mission.
        w.cohortLeader = endgameBot(*rowBot);
        w.cohortParty  = cohortPartyNow(*rowBot, PChar, tick);
        const auto* eventChar = PChar->PParty->GetLeader();
        if (eventChar == nullptr)
        {
            eventChar = PChar;
        }
        const bool farmRow     = rec != nullptr && rec->farm;
        const bool inField     = eventChar->PBattlefield != nullptr;
        const bool inEventZone = eventChar->loc.zone != nullptr && eventZone(eventChar->getZone());
        // A camp row opened while a nation trip was set is still a camp. The event is the farm, the
        // event zone, or a battlefield, and only when this party's leader is a cohort.
        const bool inEvent = farmRow || rowBot->egFarm || rowBot->egSit || inField || inEventZone;
        w.cohortEvent      = w.cohortLeader && inEvent;
        w.walking      = bot.returnUntil != timer::time_point{};
        w.heading      = bot.headingOut;
        if (rowBot != &bot)
        {
            if (rowBot->returnUntil != timer::time_point{})
            {
                w.walking = true;
            }
            if (rowBot->headingOut)
            {
                w.heading = true;
            }
        }
        w.campPull     = hasPull(PChar) && !pullMadeOnTrip(PChar);
        w.campInZone   = w.campPull && PChar->loc.zone != nullptr && pullZoneIs(PChar, PChar->getZone());
        w.realPlayer   = realParty || bot.withPlayer;
        w.questTogether = bot.afGrouped || bot.questGrouped;
        const bool others = w.accounted >= 2;
        if (w.leads && bot.mission && others)
        {
            w.sharedCircle    = partyAtTripCircle(bot, PChar, true);
            w.limitPartyFight = limitPartyFightNow(bot, PChar);
        }
        if (w.leads)
        {
            w.engagedMob = tripMobFight(bot, PChar);
        }
        if (!w.leads)
        {
            w.leaderHasTrip = rowBot != &bot && rowBot->mission.has_value();
            if (!w.leaderHasTrip)
            {
                w.leaderAtCircle = leaderAtCircle(PChar);
            }
        }
    }
    auto view = partyready::decideLeaderHold(w);
    if ((view.hold || view.memberHeld) && splitMode() && PChar != nullptr)
    {
        w.remoteUnseen = missionRemoteUnseen(PChar, tick);
        if (w.remoteUnseen)
        {
            view = partyready::decideLeaderHold(w);
        }
    }
    const auto remembered = leaderHoldMemory().find(bot.charId);
    const auto prior      = remembered != leaderHoldMemory().end() ? remembered->second.mem : partyready::LeaderHoldMemory{};
    const auto next       = partyready::noteLeaderHold(prior, view);
    if (!next.wasHeld && next.clearTicks == 0)
    {
        if (remembered != leaderHoldMemory().end())
        {
            leaderHoldMemory().erase(bot.charId);
        }
    }
    else
    {
        leaderHoldMemory()[bot.charId] = LeaderHoldRow{ next, tick, view };
    }
    return view;
}

namespace
{

auto partyHeading(const Bot& bot) -> bool
{
    return bot.headingOut || bot.returnUntil != timer::time_point{};
}

// One recruit lookup. camp: a non-farm row that has picked a camp, or a head-out (this bot or its
// leader). forming: that row exists and has neither. A farm row is neither.
struct PartyCampLook
{
    bool camp{};
    bool forming{};
};

auto partyCampLook(const Bot& bot, const CCharEntity* PChar) -> PartyCampLook
{
    PartyCampLook out;
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return out;
    }
    const auto* rec = recruitFor(PChar);
    if (rec == nullptr || rec->farm)
    {
        return out;
    }
    if (rec->campAvg > 0 || rec->atCamp || partyHeading(bot))
    {
        out.camp = true;
        return out;
    }
    const auto* lead = PChar->PParty->GetLeader();
    if (lead != nullptr && lead != PChar)
    {
        const auto* leadBot = missionBot(lead->id);
        if (leadBot != nullptr && partyHeading(*leadBot))
        {
            out.camp = true;
            return out;
        }
    }
    out.forming = true;
    return out;
}

// The same exemptions decideLeaderHold uses. Computed here: hourglass and bags run before leaderHoldView,
// and that view is empty when PARTY_LOCAL_FIRST is off.
void noteLeaderExemptions(const Bot& bot, CCharEntity* PChar, const timer::time_point tick, partytrip::Facts& facts)
{
    facts.questGrouped = bot.questGrouped;
    facts.questMission = bot.afGrouped || bot.questGrouped;
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return;
    }
    auto* lead = PChar->PParty->GetLeader();
    const bool leads = lead == PChar;
    const Bot* rowBot = &bot;
    if (!leads && lead != nullptr)
    {
        if (const auto* other = missionBot(lead->id))
        {
            rowBot = other;
        }
    }
    CBattleEntity* eventChar = PChar;
    if (lead != nullptr)
    {
        eventChar = lead;
    }
    // partyCampLook already rejected a missing or farm row, so this is not a second recruit lookup.
    const bool inField     = eventChar->PBattlefield != nullptr;
    const bool inEventZone = eventChar->loc.zone != nullptr && eventZone(eventChar->getZone());
    const bool inEvent     = rowBot->egFarm || rowBot->egSit || inField || inEventZone;
    // Wider than hold.cohortMission, which also needs the cohort party. decideLeaderHold exempts this event.
    facts.cohortMission = endgameBot(*rowBot) && inEvent;
    if (facts.questMission || facts.cohortMission)
    {
        return;
    }
    if (leads)
    {
        bool others = PChar->PParty->members.size() >= 2;
        if (!others)
        {
            others = partyAway(PChar, tick).size > static_cast<uint32>(PChar->PParty->members.size());
        }
        if (bot.mission && others && (limitPartyFightNow(bot, PChar) || partyAtTripCircle(bot, PChar, true)))
        {
            facts.battlefieldMission = true;
        }
        if (tripMobFight(bot, PChar))
        {
            facts.battlefieldMission = true;
        }
    }
    else
    {
        facts.leaderHasTrip = rowBot != &bot && rowBot->mission.has_value();
        if (!facts.leaderHasTrip)
        {
            facts.leaderAtCircle = leaderAtCircle(PChar);
        }
    }
}

} // namespace

auto partyCampBlocksTrip(Bot& bot, CCharEntity* PChar, const bool realPlayer, const partytrip::Kind kind,
                             const timer::time_point tick) -> bool
{
    if (!partyHoldsTripsOn())
    {
        return false;
    }
    // Camp first. No camp, and not a forming row under PARTY_HOLDS_FORMING, is not this hold.
    // The lookups below stay off that path. One recruit read, inside partyCampLook.
    const auto look = partyCampLook(bot, PChar);
    if (!look.camp && !(look.forming && partyHoldsFormingOn()))
    {
        return false;
    }
    if (kind == partytrip::Kind::Other)
    {
        return false;
    }
    const bool player = realPlayer || bot.withPlayer;
    // A flagged helper with no job is a normal camp member. A live job, or a claimed needy bot, is not.
    const bool helper = bot.subjobHelp || bot.subhelpHand || subhelpTaken(bot.charId) || subhelpOnJob(bot.charId);
    if (player || helper)
    {
        return false;
    }
    // Split mode: more members than this process lists. The missing one may be a real player. Same 30 s cache
    // as the nation hold. Do not drop the trip and walk to camp while that member is unseen.
    if (missionRemoteUnseen(PChar, tick))
    {
        return false;
    }
    partytrip::Facts facts;
    facts.on        = true;
    facts.camp      = look.camp;
    facts.forming   = look.forming;
    facts.formingOn = look.forming && partyHoldsFormingOn();
    facts.trip      = kind;
    noteLeaderExemptions(bot, PChar, tick, facts);
    if (partytrip::soloTripAllowed(facts))
    {
        return false;
    }
    // Close the ask. Waiting on it would skip the camp walk, and yielding would not farm again after the party.
    if (bot.subjobAskPlayer != 0 || subhelpWindowOpen(bot.charId))
    {
        closeSubjobAsk(bot);
        subhelpClearWindow(bot.charId);
    }
    return true;
}

void logPartyCampDrop(const Bot& bot, const char* kind)
{
    ShowInfoFmt("bots: {} drops its {} trip: party camp (resumes once the party ends)", bot.name, kind);
}

auto finishTrustCutscene(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    if (!questTrustsOn() || bot.trustQuest == 0 || PChar == nullptr || PChar->currentEvent == nullptr)
    {
        return false;
    }
    const auto* step = trustStepFor(nationId(PChar));
    if (step == nullptr)
    {
        return false;
    }
    const auto  eventId  = static_cast<uint16>(PChar->currentEvent->eventId);
    const auto* target   = PChar->currentEvent->targetEntity;
    const auto  targetId = target != nullptr ? target->id : 0;
    const auto  scene    = trustwalk::trustScene(targetId, step->regNpc, step->teaNpc, eventId, step->regEvent, step->regEvent2);
    if (scene == trustwalk::Scene::Register)
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Register), "registrar cutscene option 2");
        endCutscene(bot, packets, PChar, trustwalk::registerOption(eventId, step->regEvent, step->regEvent2));
        return true;
    }
    if (scene == trustwalk::Scene::Teacher)
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Teacher), "teacher cutscene option 0");
        endCutscene(bot, packets, PChar, 0);
        return true;
    }
    return false;
}

auto onTrustWalk(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const bool realPlayer,
                 const partyready::LeaderHoldView& hold) -> bool
{
    if (!questTrustsOn() || bot.trustQuest == 0 || PChar == nullptr)
    {
        return false;
    }
    const bool leaderNow = PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar;
    const bool partyGap  = PChar->PParty == nullptr && hold.stuck && hold.hold;
    const auto heldNow   = [&]() -> bool
    {
        if (leaderNow)
        {
            return hold.hold;
        }
        return partyGap || hold.memberHeld || (hold.stuck && hold.hold);
    }();
    const bool quiet      = !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange;
    const bool recruitRow = recruitByLeader(bot.charId) != nullptr;
    const bool hasParty   = PChar->PParty != nullptr;
    const bool recruiting = quiet && (trustwalk::recruitLeaderWaits(recruitRow, hasParty) || (leaderNow && recruitFor(PChar) != nullptr));
    const bool cohort     = quiet && cohortMeetFirst(bot, PChar);
    const bool resting    = bot.bcnmRestUntil != timer::time_point{} && tick < bot.bcnmRestUntil;

    trustwalk::WalkGates gates;
    gates.partyCamp  = partyCampBlocksTrip(bot, PChar, realPlayer, partytrip::Kind::Mission, tick);
    gates.campHold   = heldNow;
    gates.recruiting = recruiting;
    gates.cohort     = cohort;
    gates.missionsOn = missionsOn();
    gates.eventArea  = eventArea(PChar->getZone());
    gates.bcnmRest   = resting;
    gates.presence   = !bot.mission && PChar->PParty == nullptr && presencePinned(bot, tick) != 0;
    gates.hourglass  = bot.hourglass.has_value();

    const auto why = trustwalk::trustWalkWait(gates);
    if (trustwalk::waitHolds(why, !planArbiterB() && trustwalk::fightYieldsWalk(underAttack(PChar), fighting(PChar))))
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::waitRc(why)), trustwalk::waitLine(why));
        return false;
    }
    if (trustwalk::logsWalkCalled(static_cast<trustwalk::Rc>(bot.trustRc)))
    {
        noteTrustrc(bot, static_cast<uint8>(trustwalk::Rc::Called), "walk called from think");
    }
    return walkTrustQuest(bot, packets, PChar, tick);
}

namespace
{

// TRUST_UNLOCK monthly ciphers. The month last granted, as yyyymm, survives restarts in this char var.
constexpr auto kCipherMonthVar = "[bots]cipherMonth";

auto serverMonth() -> std::int32_t
{
    const std::time_t now = std::time(nullptr);
    std::tm           local{};
    if (localtime_r(&now, &local) == nullptr)
    {
        return 0;
    }
    return trustwalk::monthKey(local.tm_year + 1900, local.tm_mon + 1);
}

auto cipherSpellOf(const uint16 itemId) -> uint16
{
    const auto* row = xi::items::lookup(itemId);
    return row != nullptr ? trustwalk::cipherSpell(row->getSubID()) : uint16{ 0 };
}

auto cipherName(const uint16 itemId) -> std::string
{
    if (const auto* row = xi::items::lookup(itemId); row != nullptr)
    {
        return prettyName(row->getName());
    }
    return fmt::format("item {}", itemId);
}

// A permit is what xi.trust.hasPermit asks for. A bot that learned its starter spell another way (an UNBLOCK_GRANTS grant)
// has the spell but not the quest: the quest is completed as its last cutscene would, so the trade can work.
void settlePermit(Bot& bot, CCharEntity* PChar)
{
    if (hasTrustPermit(PChar))
    {
        return;
    }
    const auto* step = trustStepFor(nationId(PChar));
    if (step == nullptr ||
        !trustwalk::permitQuestDue(false, charutils::hasSpell(PChar, step->spell) != 0,
                                   charutils::getQuestStatus(PChar, step->log, static_cast<uint8>(step->quest)), bot.trustQuest != 0))
    {
        return;
    }
    completeTrustQuest(PChar, *step);
    const char* who = trustpick::nameOf(step->spell);
    ShowInfoFmt("bots: {} trust permit (quest completed: {} already known)", bot.name, who != nullptr ? who : "trust");
}

// Once per calendar month per bot: this month's ciphers whose trust it does not know and that it does not hold.
// The month is stamped only when every cipher was settled; a full inventory leaves it for the next look.
void settleCipherMonth(Bot& bot, CCharEntity* PChar)
{
    const auto nowMonth = serverMonth();
    if (nowMonth == 0 || bot.cipherMonthSeen == nowMonth)
    {
        return;
    }
    settlePermit(bot, PChar);
    if (!hasTrustPermit(PChar))
    {
        return;
    }
    if (!trustwalk::cipherMonthDue(PChar->getCharVar(kCipherMonthVar), nowMonth))
    {
        bot.cipherMonthSeen = nowMonth;
        return;
    }
    auto* bag      = PChar->getStorage(xi::Container::Inventory);
    bool  complete = true;
    for (const auto id : trustwalk::kLoginCiphers)
    {
        if (trustwalk::cipherSkipped(id))
        {
            continue;
        }
        const auto spell = cipherSpellOf(id);
        if (spell == 0 || charutils::hasSpell(PChar, spell) != 0 || charutils::HasItem(PChar, id))
        {
            continue;
        }
        if (bag == nullptr || bag->GetFreeSlotsCount() == 0)
        {
            complete = false;
            break;
        }
        auto claim = ItemClaimTransaction::start(PChar);
        if (claim == nullptr || !claim->give(xi::Container::Inventory, id, 1, Silence::Yes).has_value() || !claim->commit())
        {
            complete = false;
            break;
        }
        ShowInfoFmt("bots: {} login points: cipher {} (month {}-{:02}, review later)", bot.name, cipherName(id), nowMonth / 100, nowMonth % 100);
    }
    if (complete)
    {
        PChar->setCharVar(kCipherMonthVar, nowMonth);
        bot.cipherMonthSeen = nowMonth;
    }
}

// A held cipher, in the inventory, whose trust is not known and that is not dropped for 24 h.
void pickCipher(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr || !hasTrustPermit(PChar))
    {
        return;
    }
    for (const auto id : trustwalk::kLoginCiphers)
    {
        if (trustwalk::cipherSkipped(id) || bag->SearchItem(id) == ERROR_SLOTID)
        {
            continue;
        }
        if (const auto dropped = bot.cipherDropUntil.find(id); dropped != bot.cipherDropUntil.end() && tick < dropped->second)
        {
            continue;
        }
        const auto spell = cipherSpellOf(id);
        if (spell == 0 || charutils::hasSpell(PChar, spell) != 0)
        {
            continue;
        }
        bot.cipherItem    = id;
        bot.cipherSpellId = spell;
        bot.cipherFails   = 0;
        bot.cipherSince   = tick;
        bot.cipherWait    = {};
        bot.cipherSent    = {};
        return;
    }
}

void clearCipher(Bot& bot)
{
    // A live "cipher" route nothing owns any more ends here, as endPartyWalk ends a party walk. Another walker's route is left.
    if (bot.cipherItem != 0 && routeNamed(bot.charId, "cipher"))
    {
        endRoute(bot.charId);
    }
    bot.cipherItem    = 0;
    bot.cipherSpellId = 0;
    bot.cipherFails   = 0;
    bot.cipherSince   = {};
    bot.cipherWait    = {};
    bot.cipherSent    = {};
}

void dropCipher(Bot& bot, const timer::time_point tick, const char* why)
{
    ShowInfoFmt("bots: {} cipher {} trade dropped for 24 h ({})", bot.name, cipherName(bot.cipherItem), why);
    bot.cipherDropUntil[bot.cipherItem] = tick + std::chrono::seconds(trustwalk::kCipherDropSec);
    clearCipher(bot);
}

// Real players first: one standing by the npc, in a cutscene with it, or targeting it.
// One zone pass. Near uses realPlayerNear's filter (alive, status Normal, within kPlayerGap).
auto realPlayerOnNpc(CCharEntity* PChar, const CBaseEntity* npc) -> bool
{
    bool busy = false;
    PChar->loc.zone->ForEachChar([&](CCharEntity* other) {
        if (busy || other == nullptr || other->id == PChar->id || isPoolChar(other->id))
        {
            return;
        }
        const bool inScene = other->currentEvent != nullptr && other->currentEvent->targetEntity != nullptr && other->currentEvent->targetEntity->id == npc->id;
        const bool near    = !other->isDead() && other->status == xi::Status::Normal && distance(other->loc.p, npc->loc.p) <= kPlayerGap;
        if (inScene || near || other->m_TargID == npc->targid)
        {
            busy = true;
        }
    });
    return busy;
}

} // namespace

auto onCipherTrade(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!trustUnlockOn() || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (bot.cipherItem == 0)
    {
        // The month, the permit and the held ciphers are looked at every 5 minutes, never per tick.
        if (bot.cipherCheckAt != timer::time_point{} && tick < bot.cipherCheckAt)
        {
            return false;
        }
        bot.cipherCheckAt = tick + std::chrono::minutes(5);
        if (PChar->isInEvent() || charZoning(PChar))
        {
            return false;
        }
        settleCipherMonth(bot, PChar);
        pickCipher(bot, PChar, tick);
        if (bot.cipherItem == 0)
        {
            return false;
        }
    }
    if (charutils::hasSpell(PChar, bot.cipherSpellId) != 0)
    {
        if (bot.cipherSent != timer::time_point{})
        {
            const char* who = trustpick::nameOf(bot.cipherSpellId);
            ShowInfoFmt("bots: {} traded cipher {} -> learned {}", bot.name, cipherName(bot.cipherItem),
                        who != nullptr ? who : fmt::format("spell {}", bot.cipherSpellId));
        }
        clearCipher(bot);
        return false;
    }
    const auto  zone = static_cast<uint16>(PChar->getZone());
    const auto* reg  = trustStepFor(trustwalk::cipherCity(zone));
    // fix67: a citizen town walk, a party meet trip or a presence fill also own the bot. 41.5.65: Hanaho and Titinamu
    // (town walks) and Mamanoto (meet trip to Selbina) counted as idle, never walked to the NPC, and dropped at 20 min.
    const bool  errand = bot.mission.has_value() || cohortErrand(bot) || bot.shop.has_value() || citizenTripActive(bot.charId) ||
                        bot.partyMeet.has_value() || bot.presenceZone != 0;
    const bool  activity = bot.activity != Activity::None || bot.gather.has_value() || bot.fishing.has_value() || bot.crafting.has_value();
    // Not idle, or not in a registrar's city: this attempt ends. The next look (5 min) may start another.
    if (reg == nullptr || !trustwalk::cipherIdle(PChar->PParty != nullptr, errand, activity, bot.trustQuest != 0))
    {
        clearCipher(bot);
        return false;
    }
    if (PChar->isInEvent() || charZoning(PChar))
    {
        return false;
    }
    if (fighting(PChar) || underAttack(PChar))
    {
        return false;
    }
    const auto sinceMin = static_cast<int>(std::chrono::duration_cast<std::chrono::minutes>(tick - bot.cipherSince).count());
    if (trustwalk::cipherTrade(bot.cipherFails, false, sinceMin) == trustwalk::CipherStep::Drop)
    {
        // fix70: say where it stood, so a stall at the NPC shows in the log.
        const auto* npc = reg != nullptr ? zoneutils::GetEntity(reg->regNpc, TYPE_NPC) : nullptr;
        const float away = npc != nullptr && npc->loc.zone != nullptr && npc->getZone() == PChar->getZone() ? distance(PChar->loc.p, npc->loc.p) : -1.0f;
        const auto  why  = fmt::format("{} ({:.1f} from the npc, zone {})", bot.cipherFails >= trustwalk::kCipherFailLimit ? "3 failed trades" : "no trade in 20 min",
                                       away, static_cast<uint16>(PChar->getZone()));
        dropCipher(bot, tick, why.c_str());
        return false;
    }
    if (bot.cipherWait != timer::time_point{} && tick < bot.cipherWait)
    {
        return true;
    }
    // A trade went out 10 s ago and the spell is still unknown: that trade failed.
    if (bot.cipherSent != timer::time_point{})
    {
        bot.cipherSent  = {};
        bot.cipherFails = static_cast<uint8>(bot.cipherFails + 1);
        ShowInfoFmt("bots: {} cipher {} trade failed {}", bot.name, cipherName(bot.cipherItem), bot.cipherFails);
        return true;
    }
    const auto goal = spotAt(reg->regX, reg->regY, reg->regZ);
    if (zone != reg->regZone)
    {
        const auto move = routeToZone(PChar, static_cast<xi::ZoneId>(reg->regZone), tick, "cipher", &bot, &packets, goal);
        if (move == RouteMove::Failed)
        {
            bot.cipherFails = static_cast<uint8>(bot.cipherFails + 1);
            bot.cipherWait  = tick + std::chrono::seconds(30);
        }
        return true;
    }
    auto* entity = dynamic_cast<CNpcEntity*>(zoneutils::GetEntity(reg->regNpc, TYPE_NPC));
    if (entity == nullptr || entity->loc.zone == nullptr || entity->getZone() != PChar->getZone() || entity->PAI == nullptr || !entity->PAI->IsSpawned())
    {
        dropCipher(bot, tick, "npc missing");
        return false;
    }
    // fix70: stand where the trust walk stands (the registrar spot, within 6), not 4 yalms from the NPC itself. 41.5.68:
    // Steg, Desiree (Port Bastok) and Tomoho (Southern San d'Oria) stood silent for the whole 20 min and dropped: the
    // NPCs stand behind counters, so walkTo(npc, 4) never arrived.
    if (distance(PChar->loc.p, goal) > 6.0f && distance(PChar->loc.p, entity->loc.p) > 5.5f)
    {
        walkTo(PChar, goal, 6.0f, tick, "cipher", &bot, &packets);
        return true;
    }
    // fix71: the server refuses a trade past 6.0 from the NPC (0x036_item_transfer.cpp:70). 41.5.70: Steg stood at the
    // registrar spot 6.5 from Clarion Star and never traded. Step on to 5.5 from the NPC itself.
    if (distance(PChar->loc.p, entity->loc.p) > 5.5f)
    {
        // NPC_REACH_FIX: 5.5 was measured from the ring slot, up to 2.5 beside her, so the bot stopped as far out as 7.4.
        walkTo(PChar, entity->loc.p, npcReachFixOn() ? npcreach::kCipherWalk : 5.5f, tick, "cipher", &bot, &packets);
        return true;
    }
    if (realPlayerOnNpc(PChar, entity))
    {
        return true;
    }
    ms::Fact fact{};
    fact.items[0]  = bot.cipherItem;
    fact.counts[0] = 1;
    fact.nItems    = 1;
    bot.cipherWait = tick + std::chrono::seconds(10);
    if (!sendTrade(bot, packets, PChar, entity->id, entity->targid, fact))
    {
        bot.cipherFails = static_cast<uint8>(bot.cipherFails + 1);
        return true;
    }
    bot.cipherSent = tick;
    return true;
}

auto onMission(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool nationRuns,
               const partyready::LeaderHoldView& hold) -> bool
{
    questFightCensusTick(tick); // QUEST_FIGHT_FIX: one line an hour; off: nothing
    // The grass farm owns the bot until it ends. A nation step would call dropSide and leave the 534 want set.
    if (bot.woundsFarm)
    {
        return false;
    }
    // Ahead of the camp hold. A hold that returns used to leave the trusts out for the whole camp.
    if (bot.trustRelease && PChar != nullptr)
    {
        releaseQuestTrusts(bot, packets, PChar);
        if (PChar->PTrusts.empty())
        {
            bot.trustRelease = false;
        }
    }
    // PARTY_HOLDS_TRIPS. Typed trips are dropped by their own runners. This is the nation walk.
    if (PChar != nullptr && partyCampBlocksTrip(bot, PChar, withRealPlayer, partytrip::Kind::Mission, tick))
    {
        const bool typed = bot.mission && (bot.mission->job || bot.mission->subjob || bot.mission->lb || bot.mission->af);
        if (!typed)
        {
            const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
            if (zoning && bot.mission)
            {
                return true;
            }
            const bool scene = PChar->PBattlefield != nullptr || PChar->isInEvent() || tripMobFight(bot, PChar);
            if (bot.mission && !scene)
            {
                logPartyCampDrop(bot, "mission");
                dropTrip(bot);
            }
            if (!scene || !bot.mission)
            {
                return false;
            }
        }
    }
    // A job, subjob, limit break, or artifact trip never used to reach the hold below, so a camp leader kept it and
    // sat (missionHolds skips the head-out). Set it aside here; the hold then logs once. A cohort or quest party
    // that is on the trip together is hold.hold false and returns as before. A cutscene, a battlefield, or a fight
    // with this trip's mob keeps it. The drop line is once per bot for this hold, including when MISSIONS is off.
    if (bot.mission && (bot.mission->job || bot.mission->subjob || bot.mission->lb || bot.mission->af))
    {
        const bool inFight = PChar != nullptr && (PChar->PBattlefield != nullptr || PChar->isInEvent() || PChar->status == xi::Status::Disappear ||
                                                  PChar->requestedZoneChange || tripMobFight(bot, PChar));
        if (inFight || !hold.hold)
        {
            return false;
        }
        if (typedDropSaid().insert(bot.charId).second)
        {
            const char* kind = bot.mission->job ? "job" : bot.mission->subjob ? "subjob" : bot.mission->lb ? "limit break" : "artifact";
            const char* why  = hold.reason != nullptr ? hold.reason : "leading a party that is forming";
            ShowInfoFmt("bots: {} drops its {} trip: leads a party ({}; resumes once the party ends)", bot.name, kind, why);
        }
        dropTrip(bot);
    }
    if (!missionsOn())
    {
        if (bot.mission)
        {
            dropTrip(bot);
        }
        return false;
    }
    if (bot.citizen || (!endgameBot(bot) && !poolErrandBot(bot)))
    {
        if (bot.mission)
        {
            dropTrip(bot);
        }
        return false;
    }
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    // The quest-group mark is settled in think, before this hold was computed. A zone crossing is not the party ending.
    // (S415 R28: ahead of the cohort walk and the recruiting hold below, which keep a trip set: a set trip is
    // missionHolds in think and stops the leader's recruit walk and head-out.)
    // S415 R23 (PARTY_LOCAL_FIRST): a member of a camped party starts no mission trip: after a homepoint it walks back
    // to camp (startReturn), and a trip waits until it leaves the party. Camped: this bot or its leader is walking back
    // or heading out to the camp, or (a member, not the leader) the party holds a camp while its leader is on no
    // mission trip of its own.
    // S415 R28 (Part B 3): extended to the leader and to a party still forming (partyready::partyTripHeld). A bot-led
    // camp party with no real player (a recruit row that is not a farm, a Pull, or a head-out / walk back under way):
    // its leader starts no trip and drops one it is on (Natah walked a mission with 6 members); a member starts none
    // and drops its own unless the leader is on a mission. Missions resume once the party ends. A bot inside a
    // battlefield or an event keeps its trip.
    // The hold was decided once this tick (leaderHoldView). A shared circle, a limit-break party fight, a fight
    // with the trip's mob, an endgame cohort, and a live quest mark are already not a hold. A mate in transit counts
    // as still in the party, so a zone line does not drop a cohort trip or clear the quest mark.
    const bool leaderNow = PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar;
    // No party: the one-tick gap keeps the leader hold. Do not log "partied" for a bot with no party.
    // A stuck leader hold also blocks the trip when this bot is not GetLeader this tick.
    const bool partyGap = PChar->PParty == nullptr && hold.stuck && hold.hold;
    const bool heldNow  = leaderNow ? hold.hold : (partyGap || hold.memberHeld || (hold.stuck && hold.hold));
    if (heldNow)
    {
        const char* held = hold.reason != nullptr ? hold.reason : (leaderNow ? "leading a party that is forming" : "party forming");
        const bool inFight = PChar->PBattlefield != nullptr || PChar->isInEvent() || PChar->status == xi::Status::Disappear ||
                             PChar->requestedZoneChange || tripMobFight(bot, PChar);
        if (bot.mission && !bot.mission->job && !bot.mission->subjob && !bot.mission->lb && !bot.mission->af && !inFight)
        {
            if (!partyGap)
            {
                ShowInfoFmt("bots: {} drops its mission trip: {} ({}; resumes once the party ends)", bot.name, leaderNow ? "leads a party" : "partied", held);
            }
            dropTrip(bot);
        }
        if (!bot.mission)
        {
            if (!partyGap && missionHeldSaid().insert(bot.charId).second)
            {
                ShowInfoFmt("bots: {} holds its mission trip: {} (waits until it leaves the party)", bot.name, held);
            }
            // S415 R24: never shortens a longer backoff already set (a failed step's 5-40 min wait): armMissionWait's extend.
            bot.missionNext = partyready::extendTo(bot.missionNext, tick + checkGap());
            return false;
        }
    }
    missionHeldSaid().erase(bot.charId);
    // Outside the meeting zone a solo cohort member walks home first. The mission trip stays set.
    if (cohortMeetFirst(bot, PChar) && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
    {
        return false;
    }
    // Still recruiting. The trip stays set and does not walk while invitees are on the way.
    // recruitFor follows a lead handover; recruitByLeader can still name the previous leader for a tick.
    const bool recruiting = recruitByLeader(bot.charId) != nullptr ||
                            (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && recruitFor(PChar) != nullptr);
    if (recruiting && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
    {
        return false;
    }
    if (bot.hourglass)
    {
        return false;
    }
    // S415 R1 (ZONE_PRESENCE): a pinned fill does not start a trip. One already running is left alone.
    // A fill in a party (formed in its zone, which the pin allows) still follows its leader's battlefield.
    if (!bot.mission && PChar->PParty == nullptr && presencePinned(bot, tick) != 0)
    {
        return false;
    }
    if (withRealPlayer)
    {
        if (bot.mission && bot.mission->rank && bot.mission->rankFarm != timer::time_point{} && bot.mission->rankPause == timer::time_point{})
        {
            bot.mission->rankPause = tick;
        }
        logPaused(bot, "real player");
        return false;
    }
    if (eventArea(PChar->getZone()))
    {
        if (bot.mission)
        {
            logPaused(bot, "event area");
            dropTrip(bot);
        }
        return false;
    }
    if (bot.bcnmRestUntil != timer::time_point{})
    {
        if (tick < bot.bcnmRestUntil && usable(PChar) && PChar->PBattlefield == nullptr)
        {
            if (PChar->StatusEffectContainer == nullptr || !PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
            {
                auto packet = makePacket<GP_CLI_COMMAND_CAMP>();
                packet->as<GP_CLI_COMMAND_CAMP>()->Mode = static_cast<uint32_t>(GP_CLI_COMMAND_CAMP_MODE::On);
                send(bot, packets, *packet);
            }
            return true;
        }
        if (usable(PChar))
        {
            standUp(bot, packets, PChar);
        }
        bot.bcnmRestUntil = {};
    }

    if (!partyAllows(bot, PChar))
    {
        if (missionBcnmOn())
        {
            if (const auto* circle = leaderOnCircle(PChar); circle != nullptr)
            {
                if (!bot.mission)
                {
                    markFollow(bot, nationId(PChar));
                }
                return shadowCircle(bot, packets, PChar, tick, *circle);
            }
        }
        if (bot.mission)
        {
            logPaused(bot, "party");
            dropTrip(bot);
        }
        return false;
    }

    // After the camp hold, the cohort walk and partyAllows. A party with another bot is not left.
    if (walkTrustQuest(bot, packets, PChar, tick))
    {
        return true;
    }

    const auto nation = nationId(PChar);
    if (nation > 2)
    {
        if (bot.mission)
        {
            dropTrip(bot);
        }
        return false;
    }

    // A steered bot whose goal says no missions never starts one, including from a camp hold that did not consume the tick.
    if (!nationRuns && !bot.mission)
    {
        return false;
    }
    // S415 R52 (3) QUEST_GROUPS: a gated step waits for the level or a group (and looks for one) instead of retrying solo.
    // Quest groups start only here, after the guards above. A camp party is not turned into one.
    if (!bot.mission && bot.gateNeed != 0 && questGroupTick(bot, packets, PChar, tick))
    {
        return false;
    }
    // No trip: one eligibility check per MISSION_CHECK_SECONDS. A party member's trip does not
    // pull this bot through the chain every tick. The leader's trip already owns that party's zoning.
    if (!bot.mission && bot.missionNext != timer::time_point{} && tick < bot.missionNext)
    {
        return false;
    }
    if (!bot.mission && poolStagger(bot, tick))
    {
        return false;
    }
    // Settled between party passes: wait one pass so the session's recruit row opens before this trip.
    if (!bot.mission && cohortLoginGrace(bot, tick))
    {
        return false;
    }

    if (!bot.mission)
    {
        const auto bar      = missionRankOn() ? rankBar(PChar) : 0;
        const bool rankOpen = bar > 0 && PChar->profile.rankpoints < bar && PChar->profile.rankpoints < kRankFull;
        if (!rankOpen && (!usable(PChar) || fighting(PChar) || bot.bazaar || bot.auction))
        {
            bot.missionNext = tick + checkGap();
            return false;
        }
    }

    auto peers = collectPeers(bot, PChar);
    const Peer* stepPeer = nullptr;
    const auto* actor    = pickActor(peers, leaderChar(PChar), stepPeer);
    if (actor == nullptr || stepPeer == nullptr || stepPeer->fact == nullptr)
    {
        if (bot.mission && !bot.mission->rank)
        {
            dropTrip(bot);
        }
        return onRankPoints(bot, packets, PChar, tick);
    }
    if (bot.mission && bot.mission->rank)
    {
        dropTrip(bot);
    }

    lotMission(bot, packets, PChar);

    if (actor->bot != &bot)
    {
        markFollow(bot, nation);
        noteBeadeaux(bot, PChar, peers, stepPeer->fact);
        if (const auto* circle = circleFor(stepPeer->fact); circle != nullptr && (missionBcnmOn() || PChar->PBattlefield != nullptr))
        {
            auto*      lead        = leaderChar(PChar);
            const bool leaderThere = lead != nullptr && static_cast<uint16>(lead->getZone()) == circle->zone;
            if (fighting(PChar) && PChar->PBattlefield != nullptr)
            {
                return false;
            }
            if (fighting(PChar) && !leaderThere)
            {
                return false;
            }
            return shadowCircle(bot, packets, PChar, tick, *circle);
        }
        if (stepPeer->fact->kind == ms::Kind::Bcnm)
        {
            armDoor(bot, PChar);
        }
        if (fighting(PChar))
        {
            return false;
        }
        // A member is the one talking. The leader stays put so the party is not standing on that NPC.
        if (leaderChar(PChar) == PChar && !fightStep(stepPeer->fact->kind))
        {
            return true;
        }
        return false;
    }

    if (poolErrandBot(bot))
    {
        const auto index = factIndex(stepPeer->fact);
        const bool onIt  = bot.mission && bot.mission->fact == index;
        if (!onIt && countPoolMissionStep(nation, index) >= kPoolStepCap)
        {
            if (bot.mission)
            {
                dropTrip(bot);
            }
            bot.missionNext = tick + checkGap();
            return false;
        }
    }

    // QUEST_FIGHT_FIX: a fight parked for this bot (3 give-ups with no change) waits for the level or a party.
    if (!bot.mission && questFightFixOn())
    {
        const auto park = questfight::parkCheck(questFightBook(), bot.charId, stepPeer->fact->nation, stepPeer->fact->mission,
                                                static_cast<int>(PChar->GetMLevel()), otherPcs(PChar) > 0);
        if (park == questfight::Park::Holds)
        {
            bot.missionNext = tick + checkGap();
            return false;
        }
        if (park == questfight::Park::Unpark)
        {
            ShowInfoFmt("bots: {} unparks {} {} (lv {}{})", bot.name, nationWord(stepPeer->fact->nation), stepPeer->fact->mission, static_cast<int>(PChar->GetMLevel()),
                        otherPcs(PChar) > 0 ? ", in a party" : "");
        }
    }
    if (!bot.mission)
    {
        MissionTrip trip;
        trip.nation = nation;
        trip.act    = MissionAct::Walk;
        bot.mission = trip;
        logStarted(bot, "owns movement");
    }
    else if (bot.mission->act == MissionAct::Follow)
    {
        bot.mission->act      = MissionAct::Walk;
        bot.mission->seenInit = false;
    }
    noteBeadeaux(bot, PChar, peers, stepPeer->fact);

    // The cap counts this fact. Leaving it at 0xFFFF until retarget let every bot in a fight slip past.
    if (poolErrandBot(bot) && bot.mission && bot.mission->fact == 0xFFFF)
    {
        bot.mission->fact = factIndex(stepPeer->fact);
    }

    if (fighting(PChar) && !fightStep(stepPeer->fact->kind))
    {
        return false;
    }
    return runFact(bot, packets, PChar, tick, *stepPeer->fact, peers);
}

auto npcQueuePlace(CCharEntity* self, const position_t& at) -> int
{
    if (self == nullptr || self->loc.zone == nullptr)
    {
        return 0;
    }
    auto ticketOf = [](CCharEntity* who) -> uint32 {
        uint32 ticket = who->id;
        if (who->PParty != nullptr)
        {
            for (const auto* member : who->PParty->members)
            {
                if (member != nullptr && member->id < ticket)
                {
                    ticket = member->id;
                }
            }
        }
        return ticket;
    };
    // Idle bots, citizens, and anyone zoning are not in line. A trip aimed somewhere else is not either.
    auto waitingHere = [&](CCharEntity* other) -> bool {
        if (other->status != xi::Status::Normal)
        {
            return false;
        }
        const auto* who = missionBot(other->id);
        if (who == nullptr || who->citizen)
        {
            return false;
        }
        if (who->bag && distance(who->bag->at, at) <= 6.0f)
        {
            return true;
        }
        if (!who->mission || who->mission->act == MissionAct::Follow || who->mission->npcId == 0)
        {
            return false;
        }
        return who->mission->lookedZone == other->getZone() && distance(who->mission->at, at) <= 6.0f;
    };
    const auto          ours = ticketOf(self);
    std::array<uint32, 32> ahead{};
    int                 count    = 0;
    bool                overflow = false;
    self->loc.zone->ForEachChar([&](CCharEntity* other) {
        if (other == nullptr || other == self || other->id == self->id || !isPoolChar(other->id) || other->isDead())
        {
            return;
        }
        if (self->PParty != nullptr && other->PParty == self->PParty)
        {
            return;
        }
        if (distance(other->loc.p, at) > 6.0f || !waitingHere(other))
        {
            return;
        }
        const auto ticket = ticketOf(other);
        if (ticket >= ours)
        {
            return;
        }
        for (int i = 0; i < count; ++i)
        {
            if (ahead[static_cast<std::size_t>(i)] == ticket)
            {
                return;
            }
        }
        if (count < static_cast<int>(ahead.size()))
        {
            ahead[static_cast<std::size_t>(count)] = ticket;
            ++count;
        }
        else
        {
            overflow = true;
        }
    });
    return overflow ? count + 1 : count;
}

// The fact the bot was walking. Nation rows, job rows (1000), limit breaks (2000), subjob (3000),
// doors (4000) and expansion quests (5000) each keep their own name.
auto activeFactName(const Bot& bot) -> const char*
{
    if (!bot.mission || bot.mission->fact == 0xFFFF)
    {
        return nullptr;
    }
    // Grok AF1: an artifact trip's rows live in bot_artifact.cpp; the quest log line names the quest instead.
    if (bot.mission->af)
    {
        return nullptr;
    }
    const auto index = bot.mission->fact;
    const auto pick  = [](const ms::Fact& fact) -> const char* {
        return fact.name != nullptr && fact.name[0] != '\0' ? fact.name : nullptr;
    };
    if (bot.mission->subjob)
    {
        const auto& rows = subjobFacts();
        if (index >= 3000)
        {
            const auto at = static_cast<std::size_t>(index - 3000);
            if (at < rows.size())
            {
                return pick(rows[at]);
            }
        }
        return nullptr;
    }
    if (bot.mission->lb && index >= 2000 && index < 2000 + kLbFactCount)
    {
        if (const auto* fact = lbFactAt(static_cast<std::size_t>(index - 2000)); fact != nullptr)
        {
            return pick(*fact);
        }
        return nullptr;
    }
    if (bot.mission->job)
    {
        if (index >= kExFactBase)
        {
            const auto& rows = exFactRows();
            const auto  at   = static_cast<std::size_t>(index - kExFactBase);
            if (at < rows.size())
            {
                return pick(rows[at]);
            }
        }
        else if (index >= kDoorFactBase)
        {
            const auto& rows = doorFactRows();
            const auto  at   = static_cast<std::size_t>(index - kDoorFactBase);
            if (at < rows.size())
            {
                return pick(rows[at]);
            }
        }
        else if (index >= 1000)
        {
            const auto& rows = jobFactRows();
            const auto  at   = static_cast<std::size_t>(index - 1000);
            if (at < rows.size())
            {
                return pick(rows[at]);
            }
        }
        else if (index == 900)
        {
            if (const auto* fact = jobRainbow(); fact != nullptr)
            {
                return pick(*fact);
            }
        }
        return nullptr;
    }
    if (index < std::size(ms::kFacts))
    {
        return pick(ms::kFacts[index]);
    }
    return nullptr;
}

struct QuestWatch
{
    bool              have{};
    qlog::View        view{};
    timer::time_point next{};
    timer::time_point last{}; // Grok merge fix round (Claude #9): the last look, for the gap re-baseline
    qlog::ActHint     hint{};
    std::string       fact;
    int64_t           questStart[qlog::kQuestCount]{};
    int64_t           missionStart[3]{};
    int64_t           jobStart[23]{};
};

auto questWatches() -> std::map<uint32, QuestWatch>&
{
    static std::map<uint32, QuestWatch> rows;
    return rows;
}

auto questHour() -> qlog::Hour&
{
    static qlog::Hour hour;
    return hour;
}

auto unixNow() -> int64_t
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

void rollQuestCensus(const timer::time_point tick)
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
    next = tick + std::chrono::hours(1);
    ShowInfoFmt("{}", qlog::censusLine(questHour()));
    questHour().clear();
}

// Stamps are whole seconds. A quest that is already accepted at the first look is stamped then,
// so a later finish still has an hour count. A new mission id replaces the previous stamp.
void rememberStarts(QuestWatch& watch, const qlog::View& view, const int64_t now)
{
    for (std::size_t i = 0; i < qlog::kQuestCount; ++i)
    {
        if (view.quests[i].status == 1)
        {
            if (watch.questStart[i] == 0)
            {
                watch.questStart[i] = now;
            }
            // The licence is not an unlock. Its accept must not start the beastmaster clock.
            if (qlog::kQuests[i].track == qlog::Track::Unlock)
            {
                const auto job = qlog::kQuests[i].job;
                if (job >= 1 && job <= 22 && watch.jobStart[job] == 0)
                {
                    watch.jobStart[job] = watch.questStart[i];
                }
            }
            if (qlog::kQuests[i].track == qlog::Track::Subjob && watch.jobStart[0] == 0)
            {
                watch.jobStart[0] = watch.questStart[i];
            }
        }
        else
        {
            watch.questStart[i] = 0;
        }
    }
    for (uint8_t nation = 0; nation < 3; ++nation)
    {
        if (view.mission[nation].current < 64)
        {
            const bool changed = watch.view.mission[nation].current != view.mission[nation].current;
            if (changed || watch.missionStart[nation] == 0)
            {
                watch.missionStart[nation] = now;
            }
        }
        else
        {
            watch.missionStart[nation] = 0;
        }
    }
}

void captureAct(QuestWatch& watch, const Bot& bot)
{
    watch.hint = {};
    watch.fact.clear();
    if (!bot.mission)
    {
        return;
    }
    watch.hint.job     = bot.mission->job;
    watch.hint.subjob  = bot.mission->subjob;
    watch.hint.lb      = bot.mission->lb;
    watch.hint.mission = !bot.mission->job && !bot.mission->subjob && !bot.mission->lb && !bot.mission->af;
    watch.hint.nation  = bot.mission->nation;
    if (const auto* name = activeFactName(bot); name != nullptr)
    {
        watch.fact = name;
    }
}

auto readQuestView(CCharEntity* PChar, const Bot& bot) -> qlog::View
{
    qlog::View view;
    if (PChar == nullptr)
    {
        return view;
    }
    const auto nations = std::min<std::size_t>(3, std::size(PChar->m_missionLog));
    for (std::size_t nation = 0; nation < nations; ++nation)
    {
        const auto& log  = PChar->m_missionLog[nation];
        auto&       slot = view.mission[nation];
        slot.current     = log.current;
        slot.status      = (static_cast<uint32_t>(log.statusUpper) << 16) | log.statusLower;
        uint64_t bits    = 0;
        for (int bit = 0; bit < 64; ++bit)
        {
            if (log.complete[bit])
            {
                bits |= static_cast<uint64_t>(1) << bit;
            }
        }
        slot.complete = bits;
        if (nation < std::size(PChar->profile.rank))
        {
            slot.rank = PChar->profile.rank[nation];
        }
    }
    if (bot.mission && !bot.mission->job && !bot.mission->subjob && !bot.mission->lb && !bot.mission->af && bot.mission->nation < nations &&
        bot.mission->fact < std::size(ms::kFacts))
    {
        const auto& fact = ms::kFacts[bot.mission->fact];
        if (fact.var != nullptr)
        {
            auto& slot  = view.mission[bot.mission->nation];
            slot.varKey = bot.mission->fact;
            slot.var    = charVar(PChar, fact);
        }
    }
    for (std::size_t i = 0; i < qlog::kQuestCount; ++i)
    {
        const auto& quest = qlog::kQuests[i];
        if (quest.log >= std::size(PChar->m_questLog) || quest.stepVar == nullptr)
        {
            continue;
        }
        const auto status     = charutils::getQuestStatus(PChar, quest.log, quest.id);
        view.quests[i].status = status;
        // Accepted only. getCharVar hits the database on a cache miss, then stays in memory.
        if (status == 1)
        {
            view.quests[i].step = PChar->getCharVar(quest.stepVar);
        }
    }
    view.unlocked = PChar->jobs.unlocked;
    view.genkai   = PChar->jobs.genkai == 0 ? static_cast<uint8_t>(50) : PChar->jobs.genkai;
    return view;
}

void logQuestChange(const Bot& bot, const QuestWatch& watch, const qlog::Change& change, const int64_t now)
{
    const auto* happened = qlog::happenedWord(change, watch.hint, watch.fact.c_str());
    switch (change.ev)
    {
        case qlog::Ev::QuestStep:
            if (change.index < qlog::kQuestCount)
            {
                ShowInfoFmt("{}", qlog::questStepLine(bot.name, qlog::kQuests[change.index].name, change.from, change.to, happened));
            }
            break;
        case qlog::Ev::QuestDone:
            if (change.index < qlog::kQuestCount)
            {
                const auto hours = qlog::hoursSince(watch.questStart[change.index], now);
                ShowInfoFmt("{}", qlog::doneLine(bot.name, qlog::kQuests[change.index].name, hours));
            }
            break;
        case qlog::Ev::MissionStep:
            ShowInfoFmt("{}", qlog::missionStepLine(bot.name, qlog::nationName(change.nation), change.index, change.from, change.to, happened));
            break;
        case qlog::Ev::MissionDone:
        {
            // The stamp belongs to the mission that was current. A bit that finished
            // without that look uses 0 hours.
            int64_t start = 0;
            if (change.nation < 3 && watch.view.mission[change.nation].current == change.index)
            {
                start = watch.missionStart[change.nation];
            }
            ShowInfoFmt("{}", qlog::doneLine(bot.name, qlog::missionTitle(change.nation, change.index), qlog::hoursSince(start, now)));
            break;
        }
        case qlog::Ev::Rank:
            ShowInfoFmt("{}", qlog::rankStepLine(bot.name, qlog::nationName(change.nation), change.from, change.to));
            break;
        case qlog::Ev::Unlock:
        {
            const auto job   = static_cast<uint8_t>(change.index);
            const auto hours = job <= 22 ? qlog::hoursSince(watch.jobStart[job], now) : 0;
            ShowInfoFmt("{}", qlog::doneLine(bot.name, qlog::unlockTitle(job), hours));
            break;
        }
        case qlog::Ev::Genkai:
        {
            const auto number = qlog::breakNumber(static_cast<uint8_t>(change.to));
            int64_t    start  = 0;
            for (std::size_t i = 0; i < qlog::kQuestCount; ++i)
            {
                if (qlog::kQuests[i].lb == number && watch.questStart[i] != 0)
                {
                    start = watch.questStart[i];
                }
            }
            ShowInfoFmt("{}", qlog::doneLine(bot.name, qlog::limitTitle(number), qlog::hoursSince(start, now)));
            break;
        }
    }
}

void forgetQuestLog(const uint32 charId)
{
    questWatches().erase(charId);
    forgetGoalSeen(charId);
}

void noteQuestProgress(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    rollQuestCensus(tick);
    if (PChar == nullptr)
    {
        return;
    }
    auto& watch = questWatches()[bot.charId];
    if (watch.have && tick < watch.next)
    {
        return;
    }
    // Grok merge fix round (Claude #9): a bot not looked at for several minutes (no think: zoning, held) starts a fresh
    // baseline, so a step taken long ago is not printed as this minute's.
    if (watch.have && qlog::rebaseline(std::chrono::duration_cast<std::chrono::seconds>(tick - watch.last).count()))
    {
        watch.have = false;
    }
    watch.last = tick;
    watch.next = tick + std::chrono::seconds(60);
    const auto nowView = readQuestView(PChar, bot);
    const auto now     = unixNow();
    if (!watch.have)
    {
        rememberStarts(watch, nowView, now);
        watch.view = nowView;
        watch.have = true;
        captureAct(watch, bot);
        return;
    }
    const auto changes = qlog::diff(watch.view, nowView);
    for (const auto& change : changes)
    {
        if (qlog::genkaiEcho(changes, change))
        {
            continue;
        }
        logQuestChange(bot, watch, change, now);
        questHour().add(change);
    }
    rememberStarts(watch, nowView, now);
    watch.view = nowView;
    captureAct(watch, bot);
}

namespace errand
{

auto eventArea(const xi::ZoneId zone) -> bool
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

auto fighting(const CCharEntity* PChar) -> bool
{
    return (PChar->PAI != nullptr && PChar->PAI->IsEngaged()) || PChar->GetBattleTarget() != nullptr;
}

void standUp(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
    }
    if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        auto  packet = makePacket<GP_CLI_COMMAND_CAMP>();
        packet->as<GP_CLI_COMMAND_CAMP>()->Mode = static_cast<uint32_t>(GP_CLI_COMMAND_CAMP_MODE::Off);
        send(bot, packets, *packet);
    }
}

auto realPlayerNear(CCharEntity* PChar, const position_t& at) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    bool near = false;
    PChar->loc.zone->ForEachChar([&](CCharEntity* other) {
        if (near || other == nullptr || other->id == PChar->id || isPoolChar(other->id) || other->isDead() || other->status != xi::Status::Normal)
        {
            return;
        }
        if (distance(other->loc.p, at) <= kPlayerGap)
        {
            near = true;
        }
    });
    return near;
}

auto resolveNpc(CCharEntity* PChar, const uint32 npc, uint32& npcId, uint16& targid, position_t& at, bool& looked, xi::ZoneId& lookedZone, const bool matchStoredId) -> bool
{
    if (looked && lookedZone == PChar->getZone() && (!matchStoredId || npcId == npc))
    {
        return matchStoredId ? targid != 0 : npcId != 0;
    }
    looked     = true;
    lookedZone = PChar->getZone();
    npcId      = 0;
    targid     = 0;
    auto* entity = dynamic_cast<CNpcEntity*>(zoneutils::GetEntity(npc, TYPE_NPC));
    if (entity == nullptr || entity->loc.zone == nullptr || entity->getZone() != PChar->getZone() || entity->PAI == nullptr || !entity->PAI->IsSpawned() ||
        entity->status != xi::Status::Normal || entity->contentDisabled())
    {
        return false;
    }
    npcId  = entity->id;
    targid = entity->targid;
    at     = entity->loc.p;
    return true;
}

void sendTalk(Bot& bot, PacketSystem& packets, const uint32 id, const uint16 targid)
{
    auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
    auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
    action->UniqueNo = id;
    action->ActIndex = targid;
    action->ActionID = GP_CLI_COMMAND_ACTION_ACTIONID::Talk;
    send(bot, packets, *packet);
}

void endCutscene(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 option, const uint16 mode)
{
    const auto* target = PChar->currentEvent != nullptr ? PChar->currentEvent->targetEntity : nullptr;
    auto        packet = makePacket<GP_CLI_COMMAND_EVENTEND>();
    auto*       end    = packet->as<GP_CLI_COMMAND_EVENTEND>();
    end->UniqueNo      = target != nullptr ? target->id : PChar->id;
    end->ActIndex      = target != nullptr ? target->targid : PChar->targid;
    end->EndPara       = option;
    end->Mode          = mode;
    end->EventNum      = static_cast<uint16_t>(PChar->getZone());
    end->EventPara     = static_cast<uint16_t>(PChar->currentEvent->eventId);
    send(bot, packets, *packet);
}

void dropSide(Bot& bot, PacketSystem& packets, const timer::time_point tick, const char* reason, const bool missionStyle)
{
    if (missionStyle && (bot.bazaar || bot.auction))
    {
        return;
    }
    if (bot.fishing)
    {
        stopFishing(bot, packets, tick, reason);
    }
    if (bot.crafting)
    {
        stopCrafting(bot, tick, reason);
    }
    bot.gather.reset();
    // The first spell is still walking. The mission waits; dropping the shop here is how Mimimaka never bought Cure.
    if (!coreShopTrip(bot))
    {
        releaseShop(bot, reason);
    }
    if (!missionStyle)
    {
        return;
    }
    if (bot.woundsFarm)
    {
        endWoundsFarm(bot, tick, reason);
        return;
    }
    bot.activity = Activity::None;
}

auto gilOf(const CCharEntity* PChar) -> uint32
{
    const auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    const auto* gil = bag != nullptr ? bag->GetItem(0) : nullptr;
    return gil != nullptr ? gil->getQuantity() : 0;
}

} // namespace errand


// QUEST_FIGHT_FIX: logout drops the bot's park row. SAND1_FARM_FIX: and its farm park row. MISSION_TURNIN_FIRST:
// and its turn-in-first row.
void forgetQuestFight(const uint32 charId)
{
    questfight::forget(questFightBook(), charId);
    farmunplaced::forget(farmParkBook(), charId);
    turninfirst::forget(turninFirstBook(), charId);
}

} // namespace bots
