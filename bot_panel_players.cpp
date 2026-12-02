//
// Live state for the second screen. PANEL_PLAYERS false: this file does not query.
//
//   One row per real player on this map, upserted every 2 seconds. Pool bots are not rows.
//   The pass is one INSERT for everyone here, then one DELETE for anyone this map last wrote
//   who has left and for any row older than 60 seconds. A successful insert is remembered
//   immediately, so a failed delete retries against the row that is actually in the table.
//   No real player, and no row of ours still to drop: the pass does not query. A player in
//   another map's row is left alone unless it is older than 60 seconds.
//

#include "bots.h"

#include "common/earth_time.h"
#include "common/logging.h"
#include "common/utils.h"

#include "map/ai/ai_container.h"
#include "map/alliance.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/entities/npc_entity.h"
#include "map/entities/trust_entity.h"
#include "map/items/item_equipment.h"
#include "map/party.h"
#include "map/utils/zoneutils.h"

#include <algorithm>
#include <array>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bots
{

namespace
{

constexpr float       kNearYalms = 50.0f;
constexpr std::size_t kNearCap   = 60;
constexpr std::size_t kPartyCap  = 18;
constexpr uint32      kStaleSec  = 60;
constexpr auto        kPass      = std::chrono::seconds(2);

// What this map last successfully wrote, so a logout can be deleted without touching
// another map's newer row for the same character.
struct Stamp
{
    uint16 zone{};
    uint32 updated{};
};

std::unordered_map<uint32, Stamp> written;

struct PlayerRow
{
    uint32      charId{};
    uint16      zone{};
    uint32      updated{};
    std::string body;
};

struct Near
{
    float       dist{};
    const char* kind{};
    std::string name;
    float       x{};
    float       z{};
    uint8       hp{};
    bool        claimed{};
    bool        aggro{};
};

auto clip(std::string text, const std::size_t cap) -> std::string
{
    if (text.size() <= cap)
    {
        return text;
    }
    auto end = cap;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
    {
        --end;
    }
    text.resize(end);
    return text;
}

void appendQuoted(std::string& out, const std::string_view text)
{
    out.push_back('"');
    for (const unsigned char c : text)
    {
        switch (c)
        {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20)
                {
                    out += fmt::format("\\u{:04x}", c);
                }
                else
                {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

auto jobAbbrev(const xi::Job job) -> const char*
{
    constexpr std::array<const char*, 23> kJobs = {
        "",    "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    const auto index = static_cast<std::size_t>(static_cast<uint8>(job));
    if (index >= kJobs.size() || kJobs[index][0] == '\0')
    {
        return "";
    }
    return kJobs[index];
}

auto nonNeg(const int32 value) -> uint32
{
    return value > 0 ? static_cast<uint32>(value) : 0u;
}

auto tpOf(const int16 tp) -> uint16
{
    return tp > 0 ? static_cast<uint16>(tp) : 0u;
}

// Mob and NPC packet names, with underscores turned into the words the client shows.
auto shownName(const CBaseEntity* entity) -> std::string
{
    if (entity == nullptr)
    {
        return {};
    }
    const auto& raw = entity->packetName.empty() ? entity->getName() : entity->packetName;
    return clip(prettyName(raw), 48);
}

// mainTank and partyHealer call isDead(), which reads PAI. A member still zoning has none.
auto rolesKnown(const CCharEntity* PChar) -> bool
{
    if (PChar->PParty == nullptr || PChar->PAI == nullptr)
    {
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member == nullptr || member->PAI == nullptr)
        {
            return false;
        }
        if (const auto* owner = dynamic_cast<const CCharEntity*>(member))
        {
            for (const auto* trust : owner->PTrusts)
            {
                if (trust == nullptr || trust->PAI == nullptr)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

// Puller wins when the same person is also the tank. Empty when the party has not named one.
auto roleOf(const uint32 id, const uint32 pullerId, const uint32 healerId, const uint32 tankId) -> const char*
{
    if (pullerId != 0 && id == pullerId)
    {
        return "puller";
    }
    if (healerId != 0 && id == healerId)
    {
        return "healer";
    }
    if (tankId != 0 && id == tankId)
    {
        return "tank";
    }
    return "";
}

void appendParty(std::string& out, CCharEntity* PChar, std::unordered_set<uint32>& partyIds)
{
    partyIds.insert(PChar->id);
    out += "\"party\":[";
    if (PChar->PParty == nullptr)
    {
        out += ']';
        return;
    }

    uint32 pullerId = pullerOf(PChar);
    uint32 healerId = 0;
    uint32 tankId   = 0;
    if (rolesKnown(PChar))
    {
        if (const auto* healer = partyHealer(PChar); healer != nullptr)
        {
            healerId = healer->id;
        }
        if (const auto* tank = mainTank(PChar); tank != nullptr)
        {
            tankId = tank->id;
        }
    }

    std::size_t writtenMembers = 0;
    bool        first          = true;
    const auto  one            = [&](CBattleEntity* member)
    {
        if (member == nullptr || member->objtype != TYPE_PC || writtenMembers >= kPartyCap)
        {
            return;
        }
        partyIds.insert(member->id);
        auto* who = static_cast<CCharEntity*>(member);
        if (!first)
        {
            out += ',';
        }
        first = false;
        ++writtenMembers;

        // Same zone object is not the same room: another instance, or the other person's mog, is not a distance.
        const bool here = who->loc.zone != nullptr && who->loc.zone == PChar->loc.zone && who->PInstance == PChar->PInstance &&
                          who->m_moghouseID == PChar->m_moghouseID;
        out += "{\"name\":";
        appendQuoted(out, clip(who->getName(), 15));
        out += ",\"job\":";
        appendQuoted(out, jobAbbrev(who->GetMJob()));
        out += fmt::format(",\"lvl\":{},\"hp_pct\":{},\"mp_pct\":{},\"tp\":{},\"dist\":", who->GetMLevel(), who->GetHPP(), who->GetMPP(), tpOf(who->health.tp));
        if (here)
        {
            out += fmt::format("{:.1f}", distance(PChar->loc.p, who->loc.p, true));
        }
        else
        {
            out += "null";
        }
        out += who != nullptr && isPoolChar(who->id) ? ",\"bot\":true" : ",\"bot\":false";
        out += ",\"role\":";
        appendQuoted(out, roleOf(who->id, pullerId, healerId, tankId));
        out += '}';
    };

    if (PChar->PParty->m_PAlliance != nullptr)
    {
        for (auto* party : PChar->PParty->m_PAlliance->partyList)
        {
            if (party == nullptr)
            {
                continue;
            }
            for (auto* member : party->members)
            {
                one(member);
            }
        }
    }
    else
    {
        for (auto* member : PChar->PParty->members)
        {
            one(member);
        }
    }
    out += ']';
}

void appendEquip(std::string& out, const CCharEntity* PChar)
{
    constexpr std::array<std::pair<SLOTTYPE, const char*>, 16> kSlots = { {
        { SLOT_MAIN, "main" },
        { SLOT_SUB, "sub" },
        { SLOT_RANGED, "ranged" },
        { SLOT_AMMO, "ammo" },
        { SLOT_HEAD, "head" },
        { SLOT_BODY, "body" },
        { SLOT_HANDS, "hands" },
        { SLOT_LEGS, "legs" },
        { SLOT_FEET, "feet" },
        { SLOT_NECK, "neck" },
        { SLOT_WAIST, "waist" },
        { SLOT_EAR1, "ear1" },
        { SLOT_EAR2, "ear2" },
        { SLOT_RING1, "ring1" },
        { SLOT_RING2, "ring2" },
        { SLOT_BACK, "back" },
    } };

    out += "\"equip\":{";
    bool first = true;
    for (const auto& [slot, key] : kSlots)
    {
        if (!first)
        {
            out += ',';
        }
        first = false;
        const auto* item = PChar->getEquip(slot);
        out += fmt::format("\"{}\":{}", key, item != nullptr ? item->getID() : 0);
    }
    out += '}';
}

// True when anyone holds the claim: this party or another. Unclaimed is false.
auto claimedByAnyone(const CMobEntity* PMob) -> bool
{
    return PMob != nullptr && PMob->m_OwnerID.isSet();
}

// The mob's battle target is the player, someone in the party list, or that person's pet.
auto aggroOn(const CMobEntity* PMob, const std::unordered_set<uint32>& partyIds) -> bool
{
    if (PMob == nullptr || PMob->PAI == nullptr)
    {
        return false;
    }
    const auto* victim = PMob->GetBattleTarget();
    if (victim == nullptr)
    {
        return false;
    }
    if (partyIds.contains(victim->id))
    {
        return true;
    }
    return victim->PMaster != nullptr && partyIds.contains(victim->PMaster->id);
}

void consider(std::vector<Near>& near, const CCharEntity* PChar, const char* kind, const std::string& name, const position_t& pos, const uint8 hp,
              const bool claimed, const bool aggro)
{
    if (kind == nullptr || name.empty())
    {
        return;
    }
    const auto dist = distance(PChar->loc.p, pos, true);
    if (!(dist <= kNearYalms))
    {
        return;
    }
    near.push_back(Near{ dist, kind, name, pos.x, pos.z, hp, claimed, aggro });
}

void appendNearby(std::string& out, CCharEntity* PChar, const std::unordered_set<uint32>& partyIds)
{
    out += "\"nearby\":[";
    if (PChar->loc.zone == nullptr)
    {
        out += ']';
        return;
    }

    std::vector<Near> near;
    near.reserve(kNearCap);

    // A mog house shares the zone's coordinates. Outdoor mobs are not on that map.
    if (!PChar->inMogHouse())
    {
        PChar->loc.zone->ForEachMobInstance(PChar, [&](CMobEntity* PMob)
        {
            if (PMob == nullptr || PMob->PAI == nullptr || !PMob->PAI->IsSpawned() || PMob->isDead())
            {
                return;
            }
            consider(near, PChar, "mob", shownName(PMob), PMob->loc.p, PMob->GetHPP(), claimedByAnyone(PMob), aggroOn(PMob, partyIds));
        });
        PChar->loc.zone->ForEachAllyInstance(PChar, [&](CMobEntity* PMob)
        {
            if (PMob == nullptr || PMob->PAI == nullptr || !PMob->PAI->IsSpawned() || PMob->isDead())
            {
                return;
            }
            consider(near, PChar, "mob", shownName(PMob), PMob->loc.p, PMob->GetHPP(), claimedByAnyone(PMob), aggroOn(PMob, partyIds));
        });
        PChar->loc.zone->ForEachNpcInstance(PChar, [&](CNpcEntity* PNpc)
        {
            if (PNpc == nullptr || PNpc->status != xi::Status::Normal || PNpc->contentDisabled() || PNpc->PAI == nullptr || !PNpc->PAI->IsSpawned())
            {
                return;
            }
            if (PNpc->loc.p.x == 0.0f && PNpc->loc.p.z == 0.0f)
            {
                return;
            }
            consider(near, PChar, "npc", shownName(PNpc), PNpc->loc.p, 100, false, false);
        });
    }

    PChar->loc.zone->ForEachCharInstance(PChar, [&](CCharEntity* POther)
    {
        if (POther == nullptr || POther->id == PChar->id || POther->loc.zone == nullptr || charZoning(POther))
        {
            return;
        }
        if (PChar->m_moghouseID != POther->m_moghouseID)
        {
            return;
        }
        const char* kind = isPoolChar(POther->id) ? "bot" : "pc";
        consider(near, PChar, kind, clip(POther->getName(), 15), POther->loc.p, POther->GetHPP(), false, false);
    });

    std::sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.dist < b.dist; });
    if (near.size() > kNearCap)
    {
        near.resize(kNearCap);
    }

    bool first = true;
    for (const auto& row : near)
    {
        if (!first)
        {
            out += ',';
        }
        first = false;
        out += "{\"kind\":";
        appendQuoted(out, row.kind);
        out += ",\"name\":";
        appendQuoted(out, row.name);
        out += fmt::format(",\"x\":{:.1f},\"z\":{:.1f},\"hp_pct\":{},\"claimed\":{},\"aggro\":{}}}", row.x, row.z, row.hp, row.claimed ? "true" : "false",
                           row.aggro ? "true" : "false");
    }
    out += ']';
}

auto playerObject(CCharEntity* PChar, const uint32 updated) -> std::string
{
    std::string out;
    out.reserve(2048);
    const auto zone = static_cast<uint16>(PChar->getZone());
    std::string zoneName;
    if (PChar->loc.zone != nullptr)
    {
        zoneName = clip(prettyName(PChar->loc.zone->getName()), 64);
    }

    std::string targetName;
    uint8       targetHpp = 0;
    if (PChar->m_TargID != 0 && PChar->loc.zone != nullptr)
    {
        if (const auto* target = PChar->GetEntity(PChar->m_TargID); target != nullptr)
        {
            targetName = target->objtype == TYPE_PC ? clip(target->getName(), 15) : shownName(target);
            if (const auto* battle = dynamic_cast<const CBattleEntity*>(target); battle != nullptr)
            {
                targetHpp = battle->GetHPP();
            }
        }
    }

    std::string pullerName;
    const auto  camp = campPlace(PChar);
    if (camp.has_value())
    {
        if (const auto pullerId = pullerOf(PChar); pullerId != 0)
        {
            if (const auto* puller = zoneutils::GetChar(pullerId); puller != nullptr)
            {
                pullerName = clip(puller->getName(), 15);
            }
        }
    }

    std::unordered_set<uint32> partyIds;
    out += fmt::format("{{\"charid\":{},\"name\":", PChar->id);
    appendQuoted(out, clip(PChar->getName(), 15));
    out += fmt::format(",\"updated\":{},\"zone\":{},\"zone_name\":", updated, zone);
    appendQuoted(out, zoneName);
    out += fmt::format(",\"x\":{:.1f},\"y\":{:.1f},\"z\":{:.1f},\"rot\":{},\"mjob\":", PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z, PChar->loc.p.rotation);
    appendQuoted(out, jobAbbrev(PChar->GetMJob()));
    out += fmt::format(",\"mlvl\":{},\"sjob\":", PChar->GetMLevel());
    appendQuoted(out, jobAbbrev(PChar->GetSJob()));
    out += fmt::format(",\"slvl\":{},\"hp\":{},\"maxhp\":{},\"mp\":{},\"maxmp\":{},\"tp\":{},\"target_name\":", PChar->GetSLevel(), nonNeg(PChar->health.hp),
                       nonNeg(PChar->GetMaxHP()), nonNeg(PChar->health.mp), nonNeg(PChar->GetMaxMP()), tpOf(PChar->health.tp));
    appendQuoted(out, targetName);
    out += fmt::format(",\"target_hpp\":{},", targetHpp);
    appendParty(out, PChar, partyIds);
    if (camp.has_value())
    {
        out += fmt::format(",\"camp\":{{\"x\":{:.1f},\"z\":{:.1f},\"zone\":{},\"puller\":", camp->pos.x, camp->pos.z, static_cast<uint16>(camp->zone));
        appendQuoted(out, pullerName);
        out += '}';
    }
    else
    {
        out += ",\"camp\":null";
    }
    out += ',';
    appendEquip(out, PChar);
    out += ',';
    appendNearby(out, PChar, partyIds);
    out += '}';
    return out;
}

auto insertRows(const std::vector<PlayerRow>& rows) -> bool
{
    std::string json = "[";
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        if (i != 0)
        {
            json += ',';
        }
        json += rows[i].body;
    }
    json += ']';

    BotDbTimer t;
    const auto result = db::preparedStmt(
        "INSERT INTO bot_panel_players ("
        "charid, name, updated, zone, zone_name, x, y, z, rot, "
        "mjob, mlvl, sjob, slvl, hp, maxhp, mp, maxmp, tp, "
        "target_name, target_hpp, party, camp, equip, nearby) "
        "SELECT charid, name, updated, zone, zone_name, x, y, z, rot, "
        "mjob, mlvl, sjob, slvl, hp, maxhp, mp, maxmp, tp, "
        "target_name, target_hpp, party, camp, equip, nearby "
        "FROM JSON_TABLE(? , '$[*]' COLUMNS ("
        "charid INT UNSIGNED PATH '$.charid', "
        "name VARCHAR(15) PATH '$.name', "
        "updated INT UNSIGNED PATH '$.updated', "
        "zone SMALLINT UNSIGNED PATH '$.zone', "
        "zone_name VARCHAR(64) PATH '$.zone_name', "
        "x FLOAT PATH '$.x', "
        "y FLOAT PATH '$.y', "
        "z FLOAT PATH '$.z', "
        "rot TINYINT UNSIGNED PATH '$.rot', "
        "mjob VARCHAR(3) PATH '$.mjob', "
        "mlvl TINYINT UNSIGNED PATH '$.mlvl', "
        "sjob VARCHAR(3) PATH '$.sjob', "
        "slvl TINYINT UNSIGNED PATH '$.slvl', "
        "hp INT UNSIGNED PATH '$.hp', "
        "maxhp INT UNSIGNED PATH '$.maxhp', "
        "mp INT UNSIGNED PATH '$.mp', "
        "maxmp INT UNSIGNED PATH '$.maxmp', "
        "tp SMALLINT UNSIGNED PATH '$.tp', "
        "target_name VARCHAR(48) PATH '$.target_name', "
        "target_hpp TINYINT UNSIGNED PATH '$.target_hpp', "
        "party JSON PATH '$.party', "
        "camp JSON PATH '$.camp', "
        "equip JSON PATH '$.equip', "
        "nearby JSON PATH '$.nearby')) AS j "
        "ON DUPLICATE KEY UPDATE "
        "name = VALUES(name), updated = VALUES(updated), zone = VALUES(zone), zone_name = VALUES(zone_name), "
        "x = VALUES(x), y = VALUES(y), z = VALUES(z), rot = VALUES(rot), "
        "mjob = VALUES(mjob), mlvl = VALUES(mlvl), sjob = VALUES(sjob), slvl = VALUES(slvl), "
        "hp = VALUES(hp), maxhp = VALUES(maxhp), mp = VALUES(mp), maxmp = VALUES(maxmp), tp = VALUES(tp), "
        "target_name = VALUES(target_name), target_hpp = VALUES(target_hpp), "
        "party = VALUES(party), camp = VALUES(camp), equip = VALUES(equip), nearby = VALUES(nearby)",
        json);
    return result != nullptr;
}

// gone is a JSON array of {id, zone, updated} this map wrote and no longer sees.
// An empty array still drops rows older than cutoff.
auto deleteGone(const std::string& gone, const uint32 cutoff) -> bool
{
    BotDbTimer t;
    const auto result = db::preparedStmt(
        "DELETE p FROM bot_panel_players p "
        "LEFT JOIN JSON_TABLE(? , '$[*]' COLUMNS ("
        "charid INT UNSIGNED PATH '$.id', "
        "zone SMALLINT UNSIGNED PATH '$.zone', "
        "updated INT UNSIGNED PATH '$.updated')) AS g "
        "ON p.charid = g.charid AND p.zone = g.zone AND p.updated = g.updated "
        "WHERE p.updated < ? OR g.charid IS NOT NULL",
        gone, cutoff);
    return result != nullptr;
}

} // namespace

void writePanelPlayers()
{
    if (!panelPlayersOn())
    {
        return;
    }

    static bool logged = false;
    if (!logged)
    {
        logged = true;
        ShowInfo("bots: PANEL_PLAYERS on: writing real players to bot_panel_players every 2s");
    }

    static timer::time_point next{};
    const auto               now = timer::now();
    if (now < next)
    {
        return;
    }
    next = now + kPass;

    std::vector<uint32> ids;
    zoneutils::ForEachZone([&](CZone* PZone)
    {
        if (PZone == nullptr)
        {
            return;
        }
        PZone->ForEachChar([&](CCharEntity* PChar)
        {
            if (PChar == nullptr || isPoolChar(PChar->id) || PChar->loc.zone == nullptr || charZoning(PChar))
            {
                return;
            }
            ids.push_back(PChar->id);
        });
    });

    if (ids.empty() && written.empty())
    {
        return;
    }

    const auto              updated = earth_time::timestamp();
    std::vector<PlayerRow>  rows;
    std::unordered_set<uint32> current;
    rows.reserve(ids.size());
    for (const auto id : ids)
    {
        if (!current.insert(id).second)
        {
            continue;
        }
        auto* PChar = zoneutils::GetChar(id);
        if (PChar == nullptr || isPoolChar(PChar->id) || PChar->loc.zone == nullptr || charZoning(PChar))
        {
            current.erase(id);
            continue;
        }
        PlayerRow row;
        row.charId  = PChar->id;
        row.zone    = static_cast<uint16>(PChar->getZone());
        row.updated = updated;
        row.body    = playerObject(PChar, updated);
        rows.push_back(std::move(row));
    }

    // Remember a successful insert before the delete. A failed delete must retry the timestamp
    // that is in the table; remembering only after the delete left the old stamp, the join missed,
    // and the next empty pass forgot the row.
    if (rows.empty() || insertRows(rows))
    {
        for (const auto& row : rows)
        {
            written.insert_or_assign(row.charId, Stamp{ row.zone, row.updated });
        }
    }

    std::string         gone = "[";
    std::vector<uint32> dropIds;
    bool                firstGone = true;
    for (const auto& [id, stamp] : written)
    {
        if (current.contains(id))
        {
            continue;
        }
        if (!firstGone)
        {
            gone += ',';
        }
        firstGone = false;
        dropIds.push_back(id);
        gone += fmt::format("{{\"id\":{},\"zone\":{},\"updated\":{}}}", id, stamp.zone, stamp.updated);
    }
    gone += ']';

    const auto cutoff = updated > kStaleSec ? updated - kStaleSec : 0u;
    if (!deleteGone(gone, cutoff))
    {
        return;
    }
    for (const auto id : dropIds)
    {
        written.erase(id);
    }
}

} // namespace bots
