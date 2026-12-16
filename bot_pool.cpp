//
// Bot pool: the bot_pool table, and the accounts and characters behind it.
//

#include "bots.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/xirand.h"

#include "map/entities/char_entity.h"
#include "map/map_engine.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <ctime>
#include <deque>
#include <map>
#include <set>
#include <string_view>
#include <tuple>

#include <fmt/format.h>

namespace bots
{

// Starting job for a fresh character. The same CASE is in fresh-start-reset.sql.
// Jobs 1-6 are legal creation jobs. Anything else uses the role default: WAR, RDM, THF, or BLM.
// A Galka (race 8) starts MNK for the melee cards (DRK, SAM, DRG, BST, PUP, BLU).
auto freshStartJob(const uint8 cardJob, const uint8 race) -> uint8
{
    if (cardJob >= 1 && cardJob <= 6)
    {
        return cardJob;
    }
    const bool galka = race == 8;
    switch (cardJob)
    {
        case 7:  // PLD
        case 13: // NIN
        case 22: // RUN
            return 1; // WAR
        case 8:  // DRK
        case 9:  // BST
        case 12: // SAM
        case 14: // DRG
        case 16: // BLU
        case 18: // PUP
            return galka ? static_cast<uint8>(2) : static_cast<uint8>(1);
        case 10: // BRD
        case 17: // COR
        case 20: // SCH
        case 21: // GEO
            return 5; // RDM
        case 11: // RNG
        case 19: // DNC
            return 6; // THF
        case 15: // SMN
            return 4; // BLM
        default:
            return 1;
    }
}

namespace
{

// char_jobs columns, indexed by job id
constexpr std::array<std::string_view, 23> jobColumns = {
    "",
    "war", "mnk", "whm", "blm", "rdm", "thf", "pld", "drk", "bst", "brd", "rng",
    "sam", "nin", "drg", "smn", "blu", "cor", "pup", "dnc", "sch", "geo", "run",
};

// A job's level, unlocked and genkai, indexed by job id - 1 (queries must be literals)
constexpr std::array<db::Query, 22> jobLevelQueries = {
    "UPDATE char_jobs SET unlocked = unlocked | ?, war = ?, genkai = GREATEST(genkai, war) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, mnk = ?, genkai = GREATEST(genkai, mnk) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, whm = ?, genkai = GREATEST(genkai, whm) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, blm = ?, genkai = GREATEST(genkai, blm) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, rdm = ?, genkai = GREATEST(genkai, rdm) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, thf = ?, genkai = GREATEST(genkai, thf) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, pld = ?, genkai = GREATEST(genkai, pld) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, drk = ?, genkai = GREATEST(genkai, drk) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, bst = ?, genkai = GREATEST(genkai, bst) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, brd = ?, genkai = GREATEST(genkai, brd) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, rng = ?, genkai = GREATEST(genkai, rng) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, sam = ?, genkai = GREATEST(genkai, sam) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, nin = ?, genkai = GREATEST(genkai, nin) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, drg = ?, genkai = GREATEST(genkai, drg) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, smn = ?, genkai = GREATEST(genkai, smn) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, blu = ?, genkai = GREATEST(genkai, blu) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, cor = ?, genkai = GREATEST(genkai, cor) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, pup = ?, genkai = GREATEST(genkai, pup) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, dnc = ?, genkai = GREATEST(genkai, dnc) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, sch = ?, genkai = GREATEST(genkai, sch) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, geo = ?, genkai = GREATEST(genkai, geo) WHERE charid = ?",
    "UPDATE char_jobs SET unlocked = unlocked | ?, run = ?, genkai = GREATEST(genkai, run) WHERE charid = ?",
};

auto nextId(const db::Query query) -> uint32
{
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt(db::selected(query));
    }());
    FOR_DB_SINGLE_RESULT(rset)
    {
        return rset->get<uint32>("id") + 1;
    }

    return 0;
}

auto nameTaken(const std::string& name) -> bool
{
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT charid FROM chars WHERE charname = ? LIMIT 1", name);
    }());
    return !rset || rset->rowsCount() > 0;
}

// Nation 0 Southern San d'Oria (230), 1 Bastok Markets (235), 2 Windurst Woods (241).
auto freshStartZone(const uint8 nation) -> uint16
{
    if (nation == 1)
    {
        return 235;
    }
    if (nation == 2)
    {
        return 241;
    }
    return 230;
}

// Mirrors loginHelpers::saveCharacter, plus the level, position and home point the pool row asks for.
auto createCharacter(const std::string& name) -> bool
{
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT race, face, size, nation, job, level, zone, pos_x, pos_y, pos_z, pos_rot, "
                                "start_job, start_zone "
                                "FROM bot_pool WHERE name = ?",
                                name);
    }());
    if (!rset || !rset->next())
    {
        return false;
    }

    const auto race   = rset->get<uint8>("race");
    const auto face   = rset->get<uint8>("face");
    const auto size   = rset->get<uint8>("size");
    const auto nation = rset->get<uint8>("nation");
    const auto job    = rset->get<uint8>("job");
    const auto level  = rset->get<uint8>("level");
    const auto zone   = rset->get<uint16>("zone");
    const auto x      = rset->get<float>("pos_x");
    const auto y      = rset->get<float>("pos_y");
    const auto z      = rset->get<float>("pos_z");
    const auto rot    = rset->get<uint8>("pos_rot");
    auto       startJob  = rset->get<uint8>("start_job");
    auto       startZone = rset->get<uint16>("start_zone");

    if (job == 0 || job >= jobColumns.size())
    {
        ShowErrorFmt("bots: {} has invalid job {}", name, job);
        return false;
    }

    if (nameTaken(name))
    {
        ShowErrorFmt("bots: the name {} is already taken by another character", name);
        return false;
    }

    const auto accId  = nextId("SELECT MAX(id) AS id FROM accounts");
    const auto charId = nextId("SELECT MAX(charid) AS id FROM chars");
    if (accId == 0 || charId == 0)
    {
        return false;
    }

    // FRESH_START creates the body at start_job level 1. The pool job and level stay the card.
    // The trigger's char_jobs row is already the new-player default (jobs 1-6 at 1, genkai 50).
    // jobLevelQueries would overwrite that with the card level and raise genkai, so it does not run.
    uint8  useJob   = job;
    uint8  useLevel = level;
    uint16 useZone  = zone;
    float  useX     = x;
    float  useY     = y;
    float  useZ     = z;
    uint8  useRot   = rot;
    if (freshStartOn())
    {
        // Once. A later create of the same name does not roll a different card. Level stored here stops at 75.
        {
            bots::BotDbTimer t;
            db::preparedStmt("UPDATE bot_pool SET card_job = job, card_level = LEAST(level, 75), card_subjob = subjob, "
                             "card_sublevel = NULL WHERE name = ? AND card_job = 0",
                             name);
        }
        if (startJob == 0)
        {
            startJob  = freshStartJob(job, race);
            startZone = freshStartZone(nation);
            {
                bots::BotDbTimer t;
                db::preparedStmt("UPDATE bot_pool SET start_job = ?, start_zone = ? WHERE name = ? AND start_job = 0",
                                 startJob, startZone, name);
            }
        }
        useJob   = startJob;
        useLevel = 1;
        useZone  = startZone == 0 ? freshStartZone(nation) : startZone;
        // Keep the pool spot only when the row is already in that start city. Otherwise the origin,
        // and the login moves an origin point onto a real spot.
        if (zone != useZone)
        {
            useX   = 0.0f;
            useY   = 0.0f;
            useZ   = 0.0f;
            useRot = 0;
        }
    }

    // chars pos and home are float(7,3). An axis that does not fit is zeroed so the insert is not rejected.
    {
        position_t born{};
        born.x = useX;
        born.y = useY;
        born.z = useZ;
        if (!charsPosOk(born))
        {
            const auto fit = [](float& axis)
            {
                position_t one{};
                one.x = axis;
                if (!charsPosOk(one))
                {
                    axis = 0.0f;
                }
            };
            fit(useX);
            fit(useY);
            fit(useZ);
        }
    }

    // status 0 and an impossible hash: the login server refuses this account.
    if (!([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("INSERT INTO accounts (id, login, password, timecreate, status) VALUES (?, ?, '!', NOW(), 0)",
                                accId,
                                fmt::format("bot{}", accId));
    }()))
    {
        return false;
    }

    const bool ok =
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO chars (charid, accid, charname, pos_zone, nation, pos_x, pos_y, pos_z, pos_rot, "
                                    "home_zone, home_x, home_y, home_z, home_rot) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                                    charId, accId, name, useZone, nation, useX, useY, useZ, useRot, useZone, useX, useY, useZ, useRot);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_look (charid, face, race, size) VALUES (?, ?, ?, ?)", charId, face, race, size);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_stats (charid, mjob) VALUES (?, ?)", charId, useJob);
        }()) &&
        // The chars insert trigger already made most of these rows.
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_exp (charid) VALUES (?) ON DUPLICATE KEY UPDATE charid = charid", charId);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_flags (charid) VALUES (?) ON DUPLICATE KEY UPDATE disconnecting = disconnecting", charId);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_jobs (charid) VALUES (?) ON DUPLICATE KEY UPDATE charid = charid", charId);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_points (charid) VALUES (?) ON DUPLICATE KEY UPDATE charid = charid", charId);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_unlocks (charid) VALUES (?) ON DUPLICATE KEY UPDATE charid = charid", charId);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_profile (charid) VALUES (?) ON DUPLICATE KEY UPDATE charid = charid", charId);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_storage (charid) VALUES (?) ON DUPLICATE KEY UPDATE charid = charid", charId);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("DELETE FROM char_inventory WHERE charid = ?", charId);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("INSERT INTO char_inventory (charid) VALUES (?)", charId);
        }()) &&
        // FRESH_START leaves the trigger default. Otherwise the card job and level are written now.
        (freshStartOn() || ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt(db::selected(jobLevelQueries[job - 1]), 1u << job, level, charId);
        }())) &&
        // char_stats.mlvl stays 1 until the first login saves it, and loadPool reads it: set it now.
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("UPDATE char_stats SET mlvl = ? WHERE charid = ?", useLevel, charId);
        }()) &&
        ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("UPDATE bot_pool SET charid = ?, accid = ? WHERE name = ?", charId, accId, name);
        }());

    if (!ok)
    {
        ShowErrorFmt("bots: creating {} failed part way (account {}, char {})", name, accId, charId);
        return false;
    }

    if (freshStartOn())
    {
        ShowInfoFmt("bots: created {} (account {}, char {}, start job {} level 1, card {} level {})", name, accId, charId,
                    jobColumns[useJob], jobColumns[job], level);
    }
    else
    {
        ShowInfoFmt("bots: created {} (account {}, char {}, job {} level {})", name, accId, charId, jobColumns[job], level);
    }
    return true;
}

} // namespace

void ensureSchema()
{
    {
        bots::BotDbTimer t;
        db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_pool ("
                         "name varchar(15) NOT NULL, "
                         "enabled tinyint(1) unsigned NOT NULL DEFAULT 1, "
                         "charid int(10) unsigned NOT NULL DEFAULT 0, "
                         "accid int(10) unsigned NOT NULL DEFAULT 0, "
                         "race tinyint(2) unsigned NOT NULL DEFAULT 1, "
                         "face tinyint(2) unsigned NOT NULL DEFAULT 0, "
                         "size tinyint(1) unsigned NOT NULL DEFAULT 0, "
                         "nation tinyint(1) unsigned NOT NULL DEFAULT 0, "
                         "job tinyint(2) unsigned NOT NULL DEFAULT 1, "
                         "level tinyint(2) unsigned NOT NULL DEFAULT 1, "
                         "key_bot tinyint(1) unsigned NOT NULL DEFAULT 0, "
                         "zone smallint(3) unsigned NOT NULL DEFAULT 230, "
                         "pos_x float NOT NULL DEFAULT 0, "
                         "pos_y float NOT NULL DEFAULT 0, "
                         "pos_z float NOT NULL DEFAULT 0, "
                         "pos_rot tinyint(3) unsigned NOT NULL DEFAULT 0, "
                         "personality text NULL, "
                         "chattiness tinyint(3) unsigned NULL, "
                         "diary text NULL, "
                         "last_seen int(10) unsigned NULL, "
                         "play_style tinyint(3) unsigned NULL, "
                         "PRIMARY KEY (name)"
                         ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
    }

    // Added after the table first shipped.
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS chattiness tinyint(3) unsigned NULL AFTER personality");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS subjob tinyint(2) unsigned NULL AFTER level");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS key_bot tinyint(1) unsigned NOT NULL DEFAULT 0 AFTER subjob");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS diary text NULL AFTER chattiness");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS last_seen int(10) unsigned NULL AFTER diary");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS play_style tinyint(3) unsigned NULL AFTER last_seen");
    }
    // Which map process currently has this bot, and a zone change onto a map this process doesn't run.
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS owner_port smallint(5) unsigned NOT NULL DEFAULT 0 AFTER play_style");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS handoff_zone smallint(3) unsigned NOT NULL DEFAULT 0 AFTER owner_port");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS handoff_at int(10) unsigned NOT NULL DEFAULT 0 AFTER handoff_zone");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS handoff_from smallint(5) unsigned NOT NULL DEFAULT 0 AFTER handoff_at");
    }
    // The card. Copied once from job, level, and subjob. The reset and a level-up do not write these.
    // card_sublevel stays NULL: the pool has no sub level. 0 in card_job means the copy has not been taken.
    // The level stored here stops at 75. The planner reads LEVEL_CAP when it builds the ladder.
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS card_job tinyint(2) unsigned NOT NULL DEFAULT 0 AFTER level");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS card_level tinyint(2) unsigned NOT NULL DEFAULT 0 AFTER card_job");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS card_subjob tinyint(2) unsigned NULL AFTER card_level");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS card_sublevel tinyint(2) unsigned NULL AFTER card_subjob");
    }
    // Where a fresh character starts. 0 means not chosen yet. A re-run does not roll these again.
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS start_job tinyint(2) unsigned NOT NULL DEFAULT 0 AFTER card_sublevel");
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS start_zone smallint(3) unsigned NOT NULL DEFAULT 0 AFTER start_job");
    }
    // One row per map process. The beat is unix seconds, written while that process is up.
    // A port that stops beating is not running: its cohort sessions no longer hold a share.
    {
        bots::BotDbTimer t;
        db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_map_beat ("
                         "port smallint(5) unsigned NOT NULL, "
                         "beat int(10) unsigned NOT NULL DEFAULT 0, "
                         "PRIMARY KEY (port)"
                         ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
    }
    // Operator panel outbox. The poll reads it only while PANEL_CHAT is on.
    // (status, id) is the queued scan: oldest id first, a few rows.
    {
        bots::BotDbTimer t;
        db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_panel_say ("
                         "id int(10) unsigned NOT NULL AUTO_INCREMENT, "
                         "created timestamp NOT NULL DEFAULT CURRENT_TIMESTAMP, "
                         "speaker varchar(15) NOT NULL, "
                         "channel varchar(16) NOT NULL, "
                         "lsname varchar(20) NULL, "
                         "text varchar(255) NOT NULL, "
                         "status varchar(16) NOT NULL DEFAULT 'queued', "
                         "reason varchar(64) NULL, "
                         "handled timestamp NULL DEFAULT NULL, "
                         "PRIMARY KEY (id), "
                         "KEY idx_panel_queued (status, id)"
                         ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
    }
    // Operator panel GM queue. The poll reads it only while PANEL_GM is on.
    // created and done are unix seconds. command is the line without a leading !.
    // varchar(255) so a line over 200 bytes is still visible and can be refused.
    {
        bots::BotDbTimer t;
        db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_panel_gm ("
                         "id int(10) unsigned NOT NULL AUTO_INCREMENT, "
                         "created int(10) unsigned NOT NULL DEFAULT 0, "
                         "charname varchar(15) NOT NULL, "
                         "command varchar(255) NOT NULL, "
                         "status varchar(16) NOT NULL DEFAULT 'queued', "
                         "result varchar(500) NULL, "
                         "done int(10) unsigned NOT NULL DEFAULT 0, "
                         "PRIMARY KEY (id), "
                         "KEY idx_panel_gm_queued (status, id)"
                         ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
    }
    // Second screen. One row per real player on this map. The tick writes it only while PANEL_PLAYERS is on.
    {
        bots::BotDbTimer t;
        db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_panel_players ("
                         "charid int(10) unsigned NOT NULL, "
                         "name varchar(15) NOT NULL, "
                         "updated int(10) unsigned NOT NULL, "
                         "zone smallint(3) unsigned NOT NULL, "
                         "zone_name varchar(64) NOT NULL, "
                         "x float NOT NULL, "
                         "y float NOT NULL, "
                         "z float NOT NULL, "
                         "rot tinyint(3) unsigned NOT NULL, "
                         "mjob varchar(3) NOT NULL, "
                         "mlvl tinyint(3) unsigned NOT NULL, "
                         "sjob varchar(3) NOT NULL, "
                         "slvl tinyint(3) unsigned NOT NULL, "
                         "hp int(10) unsigned NOT NULL, "
                         "maxhp int(10) unsigned NOT NULL, "
                         "mp int(10) unsigned NOT NULL, "
                         "maxmp int(10) unsigned NOT NULL, "
                         "tp smallint(5) unsigned NOT NULL, "
                         "target_name varchar(48) NOT NULL, "
                         "target_hpp tinyint(3) unsigned NOT NULL, "
                         "party json NOT NULL, "
                         "camp json NULL, "
                         "equip json NOT NULL, "
                         "nearby json NOT NULL, "
                         "PRIMARY KEY (charid), "
                         "KEY idx_panel_players_updated (updated)"
                         ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
    }
    // GM camp marks. One-time rows stay here. modules/ SQL does not create this.
    {
        bots::BotDbTimer t;
        db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_camp_spots ("
                         "id int(10) unsigned NOT NULL AUTO_INCREMENT, "
                         "zone smallint(3) unsigned NOT NULL, "
                         "x float NOT NULL, "
                         "y float NOT NULL, "
                         "z float NOT NULL, "
                         "radius float NOT NULL, "
                         "lo tinyint(3) unsigned NOT NULL, "
                         "hi tinyint(3) unsigned NOT NULL, "
                         "name varchar(64) NOT NULL, "
                         "created_by varchar(15) NOT NULL, "
                         "created int(10) unsigned NOT NULL, "
                         "enabled tinyint(1) unsigned NOT NULL DEFAULT 1, "
                         "PRIMARY KEY (id)"
                         ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
    }
    // Built spots a GM switched off. Absent means on, which is how the spots were built.
    {
        bots::BotDbTimer t;
        db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_camp_built_off ("
                         "spot_id int(10) unsigned NOT NULL, "
                         "PRIMARY KEY (spot_id)"
                         ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
    }
    // One row. A GM change bumps rev. Every map process reloads marks when it moves. No IPC.
    {
        bots::BotDbTimer t;
        db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_camp_rev ("
                         "id tinyint(3) unsigned NOT NULL, "
                         "rev int(10) unsigned NOT NULL, "
                         "PRIMARY KEY (id)"
                         ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
        db::preparedStmt("INSERT INTO bot_camp_rev (id, rev) VALUES (1, 1) ON DUPLICATE KEY UPDATE id = id");
    }
}

namespace
{
std::map<uint32, std::string> diaryStored; // bot_pool.diary as loaded, and as noteEvent last saved it
std::map<uint32, PoolRow>     poolRows;    // loadPool fills this. refreshPoolRow updates one bot on login

template <typename Row>
void rememberPoolRow(Row& row, const uint32 id)
{
    PoolRow facts;
    if (!row->isNull("subjob"))
    {
        facts.subjobNull = false;
        facts.subjob     = row->template get<uint8>("subjob");
    }
    facts.startJob = row->template get<uint8>("start_job");
    if (!row->isNull("last_seen"))
    {
        facts.lastSeenNull = false;
        facts.lastSeen     = row->template get<uint32>("last_seen");
    }
    if (!row->isNull("play_style"))
    {
        facts.playStyleNull = false;
        facts.playStyle     = row->template get<uint8>("play_style");
    }
    if (!row->isNull("card_job"))
    {
        facts.cardJob = row->template get<uint8>("card_job");
    }
    if (!row->isNull("card_level"))
    {
        facts.cardLevel = row->template get<uint8>("card_level");
    }
    if (!row->isNull("card_subjob"))
    {
        facts.cardSubNull = false;
        facts.cardSub     = row->template get<uint8>("card_subjob");
    }
    if (!row->isNull("card_sublevel"))
    {
        facts.cardSubLevelNull = false;
        facts.cardSubLevel     = row->template get<uint8>("card_sublevel");
    }
    facts.poolJob   = row->template get<uint8>("pool_job");
    facts.poolLevel = row->template get<uint8>("pool_level");
    if (!row->isNull("personality"))
    {
        facts.personalityNull = false;
        facts.personality     = row->template get<std::string>("personality");
    }
    if (!row->isNull("chattiness"))
    {
        facts.chattinessNull = false;
        facts.chattiness     = row->template get<uint8>("chattiness");
    }
    poolRows[id] = std::move(facts);
}
} // namespace

auto poolRowOf(const uint32 charId) -> const PoolRow*
{
    const auto it = poolRows.find(charId);
    return it == poolRows.end() ? nullptr : &it->second;
}

void notePoolPlayStyle(const uint32 charId, const uint8 style)
{
    const auto it = poolRows.find(charId);
    if (it == poolRows.end())
    {
        return;
    }
    it->second.playStyleNull = false;
    it->second.playStyle     = style;
}

void notePoolLastSeen(const uint32 charId, const uint32 seen)
{
    const auto it = poolRows.find(charId);
    if (it == poolRows.end())
    {
        return;
    }
    it->second.lastSeenNull = false;
    it->second.lastSeen     = seen;
}

void notePoolCard(const uint32 charId, const uint8 job)
{
    const auto it = poolRows.find(charId);
    if (it == poolRows.end())
    {
        return;
    }
    it->second.poolJob = job;
    it->second.cardJob = job;
}

// One row, on login or arrival. loadPool's copy is from startup, and another map writes last_seen,
// play_style, and the card while this process is up.
void refreshPoolRow(const uint32 charId)
{
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt(
            "SELECT subjob, start_job, last_seen, play_style, card_job, card_level, card_subjob, card_sublevel, "
            "job AS pool_job, level AS pool_level, personality, chattiness FROM bot_pool WHERE charid = ?",
            charId);
    }());
    if (!rset || !rset->next())
    {
        return;
    }
    rememberPoolRow(rset, charId);
}

auto loadPool() -> std::vector<PoolEntry>
{
    std::vector<std::string> missing;

    if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT name FROM bot_pool WHERE enabled = 1 AND charid = 0");
    }()))
    {
        while (rset->next())
        {
            missing.emplace_back(rset->get<std::string>("name"));
        }
    }

    for (const auto& name : missing)
    {
        createCharacter(name);
    }

    std::vector<PoolEntry> pool;
    poolRows.clear();

    // JOB_CHANGE: the pool row's job is the home job, and the level is the job they are on now.
    // GREATEST(mlvl, pool level) would hide a level-1 extra job behind the home level and skip the starting areas.
    // FRESH_START uses that live mlvl either way, so a reset body is not put back at the card level.
    const auto readPool = [&](auto& rset)
    {
        FOR_DB_MULTIPLE_RESULTS(rset)
        {
            const auto charId = rset->template get<uint32>("charid");
            diaryStored[charId] = rset->isNull("diary") ? std::string{} : rset->template get<std::string>("diary");
            rememberPoolRow(rset, charId);
            const auto cohort = rset->template get<uint8>("key_bot"); // 0 pool, 1 Keystone, 2 Yamato, 3 Famiglia
            pool.push_back(PoolEntry{
                .name   = rset->template get<std::string>("name"),
                .charId = charId,
                .accId  = rset->template get<uint32>("accid"),
                .job    = rset->template get<uint8>("mjob"),
                .level  = rset->template get<uint8>("mlvl"),
                .keyBot = cohort == 1,
                .cohort = cohort,
                .nation = rset->template get<uint8>("nation"),
            });
        }
    };
    if (settingOr<bool>("bots.JOB_CHANGE", false) || freshStartOn())
    {
        auto rset = ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt(db::selected(db::Query(
           "SELECT b.name, b.charid, b.accid, b.diary, b.key_bot, b.job AS mjob, IF(s.mlvl > 0, s.mlvl, b.level) AS mlvl, c.nation, "
           "b.subjob, b.start_job, b.last_seen, b.play_style, b.card_job, b.card_level, b.card_subjob, b.card_sublevel, "
           "b.job AS pool_job, b.level AS pool_level, b.personality, b.chattiness FROM bot_pool b "
           "JOIN chars c ON c.charid = b.charid "
           "JOIN char_stats s ON s.charid = b.charid "
           "WHERE b.enabled = 1")));
        }());
        readPool(rset);
    }
    else
    {
        auto rset = ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("SELECT b.name, b.charid, b.accid, b.diary, b.key_bot, s.mjob, GREATEST(s.mlvl, b.level) AS mlvl, c.nation, "
                                    "b.subjob, b.start_job, b.last_seen, b.play_style, b.card_job, b.card_level, b.card_subjob, b.card_sublevel, "
                                    "b.job AS pool_job, b.level AS pool_level, b.personality, b.chattiness FROM bot_pool b "
                                    "JOIN chars c ON c.charid = b.charid "
                                    "JOIN char_stats s ON s.charid = b.charid "
                                    "WHERE b.enabled = 1");
        }());
        readPool(rset);
    }

    return pool;
}

namespace
{

// Set by prepareSplit. When split_ is false every helper below is a no-op and zoneLocal is true,
// so a single map process does not claim, hand off, or shrink the cap.
bool                 split_      = false;
uint16               port_       = 0;
uint32               localCount_ = 0;
uint32               allCount_   = 0;
std::set<xi::ZoneId> localZones_;
std::vector<Handoff> handoffs_;
std::map<uint16, uint16> assignedPort_; // zone id -> zone_settings.zoneport, filled by prepareSplit

constexpr uint32 kHandoffSeconds = 60;

auto unixNow() -> uint32
{
    return static_cast<uint32>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

} // namespace

auto prepareSplit() -> MapSplit
{
    localZones_.clear();
    handoffs_.clear();
    assignedPort_.clear();
    split_      = false;
    port_       = 0;
    localCount_ = 0;
    allCount_   = 0;

    uint16 seenPort = 0;
    bool   mixed    = false;
    const auto note = [&](const uint16 port)
    {
        if (port == 0)
        {
            return;
        }
        if (seenPort == 0)
        {
            seenPort = port;
        }
        else if (port != seenPort)
        {
            mixed = true;
        }
    };

    for (auto& [zoneId, PZone] : g_PZoneList)
    {
        localZones_.insert(zoneId);
        // Zone 0 ("unknown") is created on every map process with whatever zoneport its row has.
        // It is not a zone this process serves for players, so it must not count toward the port.
        if (PZone != nullptr && zoneId != xi::ZoneId{})
        {
            note(PZone->GetPort());
        }
    }
    for (const auto& [zoneId, name] : zoneutils::GetManagedZones())
    {
        (void)name;
        localZones_.insert(zoneId);
    }

    // zoneport for zones that are assigned but not loaded yet (lazy). Loaded zones already noted GetPort().
    if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT zoneid, zoneport FROM zone_settings");
    }()))
    {
        while (rset->next())
        {
            const auto zoneId   = rset->get<xi::ZoneId>("zoneid");
            const auto zonePort = rset->get<uint16>("zoneport");
            assignedPort_[static_cast<uint16>(zoneId)] = zonePort;
            if (localZones_.contains(zoneId) && zoneId != xi::ZoneId{})
            {
                note(zonePort);
            }
        }
    }

    // IP 0 returns every zone_settings row. This process serves every zone when it holds that whole list.
    const auto all = zoneutils::GetZonesAssignedToThisProcess(IPP(0, 0));
    allCount_      = static_cast<uint32>(all.size());
    localCount_    = static_cast<uint32>(localZones_.size());
    const bool servesEvery = allCount_ > 0 && localCount_ >= allCount_;

    uint32 endpoints = 0;
    if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT COUNT(*) AS n FROM (SELECT zoneip, zoneport FROM zone_settings GROUP BY zoneip, zoneport) endpoints");
    }()))
    {
        if (rset->next())
        {
            endpoints = rset->get<uint32>("n");
        }
    }

    // One zoneport across the zones we serve. Mixed ports means --ip 0 loaded every zone (single process).
    if (!mixed)
    {
        port_ = seenPort;
    }
    split_ = !servesEvery && endpoints > 1 && port_ != 0;
    if (mixed && !servesEvery && endpoints > 1)
    {
        // A process that serves only part of the zone list but sees several ports among its own zones is
        // misconfigured. It falls back to one-map rules (MAX_ONLINE, no split cap), which can place bots
        // in zones another process serves. Say so loudly rather than quietly.
        ShowErrorFmt("bots: split detection saw mixed zoneports among this process's {} zones (of {}); treating it as one map. "
                     "Check zone_settings.zoneport for the zones this process serves.",
                     localCount_, allCount_);
    }

    uint32 botZones = 0;
    if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT DISTINCT c.pos_zone AS z FROM bot_pool b "
                                "JOIN chars c ON c.charid = b.charid WHERE b.enabled = 1 AND b.charid <> 0");
    }()))
    {
        while (rset->next())
        {
            if (localZones_.contains(rset->get<xi::ZoneId>("z")))
            {
                ++botZones;
            }
        }
    }

    const auto logPort = port_ != 0 ? port_ : settings::get<uint16>("network.MAP_PORT");
    noteMapBeat();
    return MapSplit{
        .split      = split_,
        .port       = logPort,
        .zones      = localCount_,
        .botZones   = botZones,
        .processes  = endpoints,
    };
}

auto splitMode() -> bool
{
    return split_;
}

auto mapPort() -> uint16
{
    return port_;
}

auto zoneLocal(const xi::ZoneId zone) -> bool
{
    return !split_ || localZones_.contains(zone);
}

auto zonePort(const xi::ZoneId zone) -> uint16
{
    const auto ipp = IPP(zoneutils::GetZoneIPP(zone));
    return ipp.getPort();
}

namespace
{

// A port with no beat this recent is not running. Long enough that a slow tick is not a crash.
constexpr uint32 kBeatStaleSeconds = 30;

auto beatCutoff() -> uint32
{
    const auto now = unixNow();
    return now >= kBeatStaleSeconds ? now - kBeatStaleSeconds : 0;
}

auto assignedZonePort(const uint16 zone) -> uint16
{
    const auto it = assignedPort_.find(zone);
    return it == assignedPort_.end() ? 0 : it->second;
}

// Ports that have beaten recently. This process is included even if its row has not landed yet.
// Empty optional: the read failed and there is no earlier answer.
auto livePorts() -> std::optional<std::set<uint16>>
{
    struct Cache
    {
        timer::time_point at{};
        std::set<uint16>  ports{};
        bool              have{ false };
    };
    static Cache cache;

    const auto now = timer::now();
    if (cache.at != timer::time_point{} && now - cache.at < std::chrono::seconds(3))
    {
        if (!cache.have)
        {
            return std::nullopt;
        }
        return cache.ports;
    }

    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT port FROM bot_map_beat WHERE beat >= ?", beatCutoff());
    }());
    cache.at = now;
    if (!rset)
    {
        if (!cache.have)
        {
            return std::nullopt;
        }
        return cache.ports;
    }

    std::set<uint16> ports;
    while (rset->next())
    {
        ports.insert(rset->get<uint16>("port"));
    }
    if (port_ != 0)
    {
        ports.insert(port_);
    }
    cache.ports = std::move(ports);
    cache.have  = true;
    return cache.ports;
}

// Cohort rows left by a process that used to beat and then stopped. A port with no row yet
// is still starting, and is left alone. A live port's beat is newer than the cutoff.
void releaseDeadCohorts()
{
    if (!split_ || port_ == 0)
    {
        return;
    }

    const auto cutoff = beatCutoff();
    const auto dropped = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("DELETE s FROM accounts_sessions s "
                                "JOIN bot_pool b ON b.charid = s.charid "
                                "JOIN bot_map_beat m ON m.port = s.server_port "
                                "WHERE b.enabled = 1 AND b.key_bot BETWEEN 1 AND 4 "
                                "AND s.server_port <> ? AND m.beat < ?",
                                port_, cutoff);
    }());
    if (dropped && dropped->rowsAffected() > 0)
    {
        ShowInfoFmt("bots: released {} cohort session(s) on a map that is not running", dropped->rowsAffected());
    }

    {
        bots::BotDbTimer t;
        db::preparedStmt("UPDATE bot_pool b "
                         "JOIN bot_map_beat m ON m.port = b.owner_port "
                         "LEFT JOIN accounts_sessions s ON s.charid = b.charid "
                         "SET b.owner_port = 0, b.handoff_zone = 0, b.handoff_at = 0, b.handoff_from = 0 "
                         "WHERE b.enabled = 1 AND b.key_bot BETWEEN 1 AND 4 "
                         "AND b.owner_port <> ? AND m.beat < ? "
                         "AND (s.charid IS NULL OR s.server_port = b.owner_port)",
                         port_, cutoff);
    }
}

} // namespace

void noteMapBeat()
{
    if (!split_ || port_ == 0)
    {
        return;
    }

    // The time-server tick is a couple of seconds. One write per three seconds is enough:
    // a dead port is only noticed after kBeatStaleSeconds.
    static timer::time_point next{};
    const auto now = timer::now();
    if (next != timer::time_point{} && now < next)
    {
        return;
    }
    next = now + std::chrono::seconds(3);

    {
        bots::BotDbTimer t;
        db::preparedStmt("INSERT INTO bot_map_beat (port, beat) VALUES (?, ?) "
                         "ON DUPLICATE KEY UPDATE beat = VALUES(beat)",
                         port_, unixNow());
    }
}

void warnUnknownHome(const uint8 id, const std::string& name)
{
    static std::array<bool, 5> warned{};
    if (id >= warned.size() || warned[id])
    {
        return;
    }
    warned[id] = true;
    const auto* word = cohortWord(id);
    ShowWarningFmt("bots: {} home '{}' is not a city name; using the default", word != nullptr ? word : "cohort", name);
}

void warnNoCohortCity(const uint8 id)
{
    static std::array<bool, 5> warned{};
    if (id >= warned.size() || warned[id])
    {
        return;
    }
    warned[id] = true;
    ShowWarningFmt("bots: cohort {} has no home city; it will not log in", id);
}

auto cohortFallbackHost(const uint8 id) -> bool
{
    if (!split_ || port_ == 0)
    {
        return false;
    }
    const auto* city = cohortCity(id);
    if (city == nullptr)
    {
        return false;
    }

    const auto ports = livePorts();
    if (!ports)
    {
        return false;
    }

    // The meeting zone's process is up. It recruits, even if this process has other zones of the city.
    const auto gatherPort = assignedZonePort(city->gather);
    if (gatherPort != 0 && ports->contains(gatherPort))
    {
        return false;
    }

    uint16 best = 0;
    for (uint8 i = 0; i < city->count; ++i)
    {
        const auto zonePort = assignedZonePort(city->zones[i]);
        if (zonePort == 0 || !ports->contains(zonePort))
        {
            continue;
        }
        if (best == 0 || zonePort < best)
        {
            best = zonePort;
        }
    }

    const auto* word = cohortWord(id);
    const char* name = word != nullptr ? word : "cohort";
    if (best == 0)
    {
        static std::array<bool, 5> warned{};
        if (id < warned.size() && !warned[id])
        {
            warned[id] = true;
            ShowWarningFmt("bots: {} meeting zone {} is not on a running map, and no running map has another zone of that city",
                           name, city->gather);
        }
        return false;
    }
    if (best != port_)
    {
        return false;
    }

    static std::array<bool, 5> took{};
    if (id < took.size() && !took[id])
    {
        took[id] = true;
        ShowWarningFmt("bots: {} meeting zone {} is not on a running map; this map ({}) is recruiting them",
                       name, city->gather, port_);
    }
    return true;
}

auto writtenMapCap() -> uint32
{
    // A port key is for a split. One map ignores it, so a shared file prepared for later
    // still follows MAX_ONLINE until split mode is actually on. MAP_CAP itself still applies.
    if (split_)
    {
        const auto port = port_ != 0 ? port_ : settings::get<uint16>("network.MAP_PORT");
        if (port != 0)
        {
            const auto key = fmt::format("bots.MAP_CAP_{}", port);
            if (settings::settingsMap.find(std::string_view{ key }) != settings::settingsMap.end())
            {
                return settings::get<uint32>(key);
            }
        }
    }
    return settingOr<uint32>("bots.MAP_CAP", 0);
}

auto mapCensusOn() -> bool
{
    return split_ || writtenMapCap() > 0;
}

auto cohortSessionCount(const uint8 cohort) -> std::optional<uint32>
{
    if (cohort == 0 || cohort >= 5 || !split_)
    {
        return std::nullopt;
    }

    // One query for every cohort, on the handoff interval, not once a second per cohort.
    // The number is sessions on other ports that are still beating. Loading bots on this
    // map have no session yet, so they are not subtracted from a world total.
    // A failed read keeps the last good numbers. Empty means no count has succeeded yet.
    struct Cache
    {
        timer::time_point     at{};
        std::array<uint32, 5> n{};
        bool                  ok{ false };
    };
    static Cache cache;

    const auto now = timer::now();
    if (cache.at == timer::time_point{} || now - cache.at >= std::chrono::seconds(3))
    {
        releaseDeadCohorts();
        const auto rset = ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("SELECT b.key_bot AS id, COUNT(*) AS n FROM bot_pool b "
                                    "JOIN accounts_sessions s ON s.charid = b.charid "
                                    "JOIN bot_map_beat m ON m.port = s.server_port AND m.beat >= ? "
                                    "WHERE b.enabled = 1 AND b.key_bot BETWEEN 1 AND 4 AND s.server_port <> ? "
                                    "GROUP BY b.key_bot",
                                    beatCutoff(), port_);
        }());
        cache.at = now;
        if (rset)
        {
            cache.n.fill(0);
            while (rset->next())
            {
                const auto id = rset->get<uint8>("id");
                if (id < cache.n.size())
                {
                    cache.n[id] = rset->get<uint32>("n");
                }
            }
            cache.ok = true;
        }
    }

    if (!cache.ok)
    {
        return std::nullopt;
    }
    return cache.n[cohort];
}

namespace
{

// False until the module tick says KEEP_ONLINE is holding an empty server. Startup then still
// reports MAX_ONLINE, which is what the cap is until that tick.
bool gEmptyHold = false;

void noteCapSwitch(const bool useEmpty, const uint32 cap)
{
    static bool   have     = false;
    static bool   wasEmpty = false;
    static uint32 wasCap   = 0;
    // One line when the presence cap actually changes. A settings edit that does not flip
    // empty against full does not claim a player arrived or left.
    if (have && useEmpty != wasEmpty && cap != wasCap)
    {
        ShowInfoFmt("bots: pool cap {} -> {} ({})", wasCap, cap, useEmpty ? "player off" : "player on");
    }
    have     = true;
    wasEmpty = useEmpty;
    wasCap   = cap;
}

} // namespace

void noteEmptyHold(const bool holding)
{
    gEmptyHold = holding;
}

auto localOnlineCap() -> uint32
{
    // A written cap is this process's own ceiling. 0 leaves the rule below, so one map with
    // MAP_CAP at 0 still returns MAX_ONLINE and a split with no cap still uses the zone share.
    // EMPTY_MAX_ONLINE (0 off) replaces MAX_ONLINE only while KEEP_ONLINE is holding an empty
    // server. The share below still applies, so a split keeps the same fraction of whichever cap.
    const auto written = writtenMapCap();
    if (written > 0)
    {
        noteCapSwitch(false, written);
        return written;
    }

    const auto emptyCap = settingOr<uint32>("bots.EMPTY_MAX_ONLINE", 0);
    const bool useEmpty = gEmptyHold && emptyCap > 0;
    const auto cap      = useEmpty ? emptyCap : settingOr<uint32>("bots.MAX_ONLINE", 36);
    if (!split_ || allCount_ == 0)
    {
        noteCapSwitch(useEmpty, cap);
        return cap;
    }

    // This process's share of the pool, by how many zones it serves. A small share still logs one bot in.
    auto share = static_cast<uint32>((static_cast<uint64>(cap) * localCount_ + allCount_ / 2) / allCount_);
    if (share == 0 && cap > 0 && localCount_ > 0)
    {
        share = 1;
    }
    noteCapSwitch(useEmpty, share);
    return share;
}

auto homeZone(const uint32 charId) -> xi::ZoneId
{
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT zone AS z FROM bot_pool WHERE charid = ? LIMIT 1", charId);
    }());
    if (rset && rset->next())
    {
        return rset->get<xi::ZoneId>("z");
    }
    return xi::ZoneId{};
}

auto charZone(const uint32 charId) -> xi::ZoneId
{
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT pos_zone AS z FROM chars WHERE charid = ? LIMIT 1", charId);
    }());
    if (rset && rset->next())
    {
        return rset->get<xi::ZoneId>("z");
    }
    return xi::ZoneId{};
}

auto claimBot(const uint32 charId) -> bool
{
    if (!split_)
    {
        return true;
    }

    // Changed rows only: already owning the bot updates nothing, so the SELECT confirms it.
    const auto updated = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("UPDATE bot_pool SET owner_port = ? WHERE charid = ? AND owner_port IN (0, ?) AND handoff_zone = 0",
                                port_, charId, port_);
    }());
    if (updated && updated->rowsAffected() > 0)
    {
        return true;
    }

    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT owner_port, handoff_zone FROM bot_pool WHERE charid = ? LIMIT 1", charId);
    }());
    if (rset && rset->next())
    {
        return rset->get<uint16>("owner_port") == port_ && rset->get<uint16>("handoff_zone") == 0;
    }
    return false;
}

void releaseBot(const uint32 charId)
{
    if (!split_)
    {
        return;
    }

    {
        bots::BotDbTimer t;
        db::preparedStmt("UPDATE bot_pool SET owner_port = 0 WHERE charid = ? AND owner_port = ? AND handoff_zone = 0", charId, port_);
    }
}

auto noteHandoff(const uint32 charId, const xi::ZoneId zone, const uint16 toPort) -> bool
{
    if (!split_ || toPort == 0 || toPort == port_)
    {
        return false;
    }

    const auto updated = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("UPDATE bot_pool SET owner_port = ?, handoff_zone = ?, handoff_at = ?, handoff_from = ? "
                                "WHERE charid = ? AND owner_port = ?",
                                toPort, zone, unixNow(), port_, charId, port_);
    }());
    return updated && updated->rowsAffected() > 0;
}

void queueHandoff(const uint32 charId, const xi::ZoneId zone, const position_t& pos)
{
    if (!split_)
    {
        return;
    }

    for (auto& row : handoffs_)
    {
        if (row.charId == charId)
        {
            row.zone = zone;
            row.pos  = pos;
            return;
        }
    }
    handoffs_.push_back(Handoff{ charId, zone, pos });
}

auto takeHandoffs() -> std::vector<Handoff>
{
    std::vector<Handoff> out;
    out.swap(handoffs_);
    return out;
}

void expireHandoffs()
{
    if (!split_)
    {
        return;
    }

    const auto now = unixNow();
    if (now < kHandoffSeconds)
    {
        return;
    }
    const auto cutoff = now - kHandoffSeconds;

    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT charid, name, handoff_zone FROM bot_pool "
                                "WHERE handoff_zone <> 0 AND handoff_at > 0 AND handoff_at < ?",
                                cutoff);
    }());
    if (!rset)
    {
        return;
    }

    while (rset->next())
    {
        const auto charId = rset->get<uint32>("charid");
        const auto name   = rset->get<std::string>("name");
        const auto zone   = rset->get<uint16>("handoff_zone");
        const auto updated = ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("UPDATE bot_pool SET owner_port = 0, handoff_zone = 0, handoff_at = 0, handoff_from = 0 "
                                    "WHERE charid = ? AND handoff_zone <> 0 AND handoff_at > 0 AND handoff_at < ?",
                                    charId, cutoff);
        }());
        if (updated && updated->rowsAffected() > 0)
        {
            // The handoff kept the session so the party row would survive the crossing. Nobody took it.
            {
                bots::BotDbTimer t;
                db::preparedStmt("DELETE FROM accounts_sessions WHERE charid = ?", charId);
            }
            ShowInfoFmt("bots: {} handoff expired (zone {}); back in the pool", name, zone);
        }
    }
}

auto listArrivals() -> std::vector<Arrival>
{
    std::vector<Arrival> rows;
    if (!split_)
    {
        return rows;
    }

    const auto now = unixNow();
    const auto cutoff = now >= kHandoffSeconds ? now - kHandoffSeconds : 0;
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT b.name, b.charid, b.accid, b.handoff_zone, b.handoff_from, s.mjob, GREATEST(s.mlvl, b.level) AS mlvl "
                                "FROM bot_pool b "
                                "JOIN chars c ON c.charid = b.charid "
                                "JOIN char_stats s ON s.charid = b.charid "
                                "WHERE b.enabled = 1 AND b.handoff_zone <> 0 AND b.handoff_at >= ?",
                                cutoff);
    }());
    if (!rset)
    {
        return rows;
    }

    while (rset->next())
    {
        const auto zone = rset->get<xi::ZoneId>("handoff_zone");
        if (!localZones_.contains(zone))
        {
            continue;
        }
        rows.push_back(Arrival{
            .charId   = rset->get<uint32>("charid"),
            .accId    = rset->get<uint32>("accid"),
            .name     = rset->get<std::string>("name"),
            .job      = rset->get<uint8>("mjob"),
            .level    = rset->get<uint8>("mlvl"),
            .zone     = zone,
            .fromPort = rset->get<uint16>("handoff_from"),
        });
    }
    return rows;
}

auto claimArrival(const uint32 charId, const xi::ZoneId zone) -> bool
{
    if (!split_)
    {
        return false;
    }

    // handoff_zone changes, so a row we already own still counts as affected. Another map's claim does not match.
    const auto updated = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("UPDATE bot_pool SET owner_port = ?, handoff_zone = 0, handoff_at = 0, handoff_from = 0 "
                                "WHERE charid = ? AND handoff_zone = ? AND owner_port IN (0, ?)",
                                port_, charId, zone, port_);
    }());
    return updated && updated->rowsAffected() > 0;
}

// A crashed map server leaves bot sessions and party rows behind.
// One process: every bot, as before. Split: only rows for this process's port.
void clearStaleState(const uint16 port, const bool split)
{
    if (!split)
    {
        {
            bots::BotDbTimer t;
            db::preparedStmt("DELETE s FROM accounts_sessions s JOIN bot_pool b ON b.charid = s.charid");
        }
        {
            bots::BotDbTimer t;
            db::preparedStmt("DELETE p FROM accounts_parties p JOIN bot_pool b ON b.charid = p.charid");
        }
        return;
    }

    {
        bots::BotDbTimer t;
        db::preparedStmt("DELETE s FROM accounts_sessions s JOIN bot_pool b ON b.charid = s.charid WHERE s.server_port = ?", port);
    }
    // owner_port 0 with no session is a leftover from before the column existed, or a logout that kept a party row.
    // A bot online on another map has a session, or already has that map's port, and is left alone.
    {
        bots::BotDbTimer t;
        db::preparedStmt("DELETE p FROM accounts_parties p JOIN bot_pool b ON b.charid = p.charid "
                         "LEFT JOIN accounts_sessions s ON s.charid = p.charid "
                         "WHERE b.owner_port = ? OR (b.owner_port = 0 AND s.charid IS NULL)",
                         port);
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("UPDATE bot_pool SET owner_port = 0, handoff_zone = 0, handoff_at = 0, handoff_from = 0 WHERE owner_port = ?", port);
    }
}

auto countRealPlayers() -> uint32
{
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT COUNT(*) AS n FROM accounts_sessions s "
                                "LEFT JOIN bot_pool b ON b.charid = s.charid WHERE b.charid IS NULL");
    }());
    FOR_DB_SINGLE_RESULT(rset)
    {
        return rset->get<uint32>("n");
    }

    return 0;
}

namespace
{
std::set<uint32> poolChars;
std::set<uint32> keyChars;
std::set<uint32> jpChars;
std::set<uint32> windyChars;
std::set<uint32> haremChars;
} // namespace

void registerPoolChar(const uint32 charId)
{
    poolChars.insert(charId);
}

auto isPoolChar(const uint32 charId) -> bool
{
    return poolChars.contains(charId);
}

void registerKeyChar(const uint32 charId)
{
    keyChars.insert(charId);
}

auto isKeyChar(const uint32 charId) -> bool
{
    return keyChars.contains(charId);
}

void registerJpChar(const uint32 charId)
{
    jpChars.insert(charId);
}

auto isJpChar(const uint32 charId) -> bool
{
    return jpChars.contains(charId);
}

void registerWindyChar(const uint32 charId)
{
    windyChars.insert(charId);
}

auto isWindyChar(const uint32 charId) -> bool
{
    return windyChars.contains(charId);
}

void registerHaremChar(const uint32 charId)
{
    haremChars.insert(charId);
}

auto isHaremChar(const uint32 charId) -> bool
{
    return haremChars.contains(charId);
}

void flagKeyBots(std::vector<PoolEntry>& pool)
{
    if (!keyBotsOn())
    {
        return;
    }

    // FRESH_START's SQL rows are the cohort. After that reset every live level is 1, so this
    // fill would flag pool bots into Keystone. It does not run then, and it does not clear a
    // flag that is already set. ENDGAME_WAKE alone still fills. The UPDATE requires key_bot = 0,
    // so it cannot take a flag off a row the SQL already set.
    if (freshStartOn())
    {
        return;
    }

    const auto cap = keyBotsPool();
    std::size_t have = 0;
    for (const auto& entry : pool)
    {
        if (entry.keyBot)
        {
            ++have;
        }
    }
    if (have >= cap)
    {
        return;
    }

    // Townsfolk never party. Leave them out so a flagged bot can actually join Keystone.
    const auto citizens = citizenIds(pool);
    std::vector<PoolEntry*> open;
    for (auto& entry : pool)
    {
        // Cohort 2 is Yamato, 3 is Famiglia, 4 is the Harem. Never flag those rows as Keystone, and the
        // UPDATE below also requires key_bot = 0 so a re-run cannot change a 2, a 3, or a 4 into a 1.
        // Grok merge fix round (Claude #2, agy #5): a crafter row (flagCrafters runs first) is not taken either.
        if (entry.cohort != 0 || entry.keyBot || entry.sage || entry.crafter != 0 || entry.filler || entry.subhelp || entry.charId == 0 || citizens.contains(entry.charId))
        {
            continue;
        }
        open.push_back(&entry);
    }
    std::ranges::sort(open, [](const PoolEntry* a, const PoolEntry* b)
                      {
                          if (a->level != b->level)
                          {
                              return a->level > b->level;
                          }
                          return a->name < b->name;
                      });

    const auto need = static_cast<uint32>(std::min<std::size_t>(cap - have, open.size()));
    std::array<uint32, 4> want{};
    want[0] = keyQuota(need, 0);
    want[1] = keyQuota(need, 1);
    want[2] = keyQuota(need, 2);
    want[3] = need - std::min(need, want[0] + want[1] + want[2]);

    std::vector<PoolEntry*> picked;
    std::map<uint8, int>    damageJobs;
    const auto taken = [&](const PoolEntry* entry)
    {
        return std::ranges::find(picked, entry) != picked.end();
    };
    const auto take = [&](const int role) -> bool
    {
        PoolEntry* best  = nullptr;
        int        bestN = 0;
        for (auto* entry : open)
        {
            if (taken(entry) || (role >= 0 && keyRole(entry->job) != static_cast<uint8>(role)))
            {
                continue;
            }
            if (role != 3)
            {
                best = entry;
                break;
            }
            const int n = damageJobs[entry->job];
            if (best == nullptr || n < bestN || (n == bestN && entry->level > best->level))
            {
                best  = entry;
                bestN = n;
            }
        }
        if (best == nullptr)
        {
            return false;
        }
        picked.push_back(best);
        if (keyRole(best->job) == 3)
        {
            damageJobs[best->job]++;
        }
        return true;
    };

    for (uint8 role = 0; role < 4; ++role)
    {
        for (uint32 n = 0; n < want[role]; ++n)
        {
            if (!take(role))
            {
                break;
            }
        }
    }
    while (picked.size() < need)
    {
        if (!take(-1))
        {
            break;
        }
    }

    // One round trip for the whole fill. The old loop was one UPDATE per name.
    std::vector<uint32> ids;
    ids.reserve(picked.size());
    for (const auto* entry : picked)
    {
        ids.push_back(entry->charId);
    }
    if (!ids.empty() && !([&]
                          {
                              bots::BotDbTimer t;
                              return db::transaction(
                                  [&]()
                                  {
                                      db::executeBulk(
                                          "UPDATE bot_pool SET key_bot = 1 WHERE charid = ? AND key_bot = 0",
                                          ids,
                                          [](const uint32 id) { return std::make_tuple(id); });
                                  });
                          }()))
    {
        ShowErrorFmt("bots: could not flag key bots");
        return;
    }
    for (auto* entry : picked)
    {
        entry->keyBot = true;
        entry->cohort = 1;
        const auto jobName = entry->job < jobColumns.size() && !jobColumns[entry->job].empty() ? std::string(jobColumns[entry->job])
                                                                                                : std::to_string(entry->job);
        ShowInfoFmt("bots: key bot {} ({} {})", entry->name, jobName, static_cast<int>(entry->level));
    }
}

void flagHarem(std::vector<PoolEntry>& pool)
{
    if (!haremOn())
    {
        return;
    }

    const auto cap = haremSize();
    std::size_t have = 0;
    for (const auto& entry : pool)
    {
        if (entry.cohort == 4)
        {
            ++have;
        }
    }
    if (have >= cap)
    {
        return;
    }

    // Women already in Jeuno, level 20 or more, still in the pool. A card with no combat job is
    // rewritten to the role the roster is short of, then she is flagged.
    std::map<uint32, uint8> raceOf;
    std::map<uint32, uint8> cardOf;
    std::set<uint32>        reached;
    if (const auto rset = db::preparedStmt(
            "SELECT b.charid, cl.race, b.job, b.card_job, c.pos_zone, c.home_zone, b.zone AS pool_zone "
            "FROM bot_pool b "
            "JOIN chars c ON c.charid = b.charid "
            "JOIN char_look cl ON cl.charid = b.charid "
            "WHERE b.enabled = 1 AND b.key_bot = 0"))
    {
        while (rset->next())
        {
            const auto id   = rset->get<uint32>("charid");
            const auto race = rset->get<uint8>("race");
            raceOf[id]      = race;
            const auto card = rset->get<uint8>("card_job");
            cardOf[id]      = card != 0 ? card : rset->get<uint8>("job");
            const auto inJeuno = [](const uint16 zone) { return zone >= 243 && zone <= 246; };
            if (inJeuno(rset->get<uint16>("pos_zone")) || inJeuno(rset->get<uint16>("home_zone")) || inJeuno(rset->get<uint16>("pool_zone")))
            {
                reached.insert(id);
            }
        }
    }

    const auto citizens = citizenIds(pool);
    std::vector<PoolEntry*> open;
    for (auto& entry : pool)
    {
        const auto race = raceOf.find(entry.charId);
        const bool female = race != raceOf.end() && (race->second == 2 || race->second == 4 || race->second == 6 || race->second == 7);
        if (entry.cohort != 0 || entry.sage || entry.crafter != 0 || entry.filler || entry.subhelp || entry.charId == 0 || entry.level < 20 || !female || !reached.contains(entry.charId) || citizens.contains(entry.charId))
        {
            continue;
        }
        open.push_back(&entry);
    }
    std::ranges::sort(open, [](const PoolEntry* a, const PoolEntry* b)
                      {
                          if (a->level != b->level)
                          {
                              return a->level > b->level;
                          }
                          return a->name < b->name;
                      });

    std::array<uint32, 4> haveRole{};
    for (const auto& entry : pool)
    {
        if (entry.cohort == 4)
        {
            const auto role = keyRole(entry.job);
            if (role < haveRole.size())
            {
                ++haveRole[role];
            }
        }
    }
    constexpr uint8 kRewrite[4] = { 7, 3, 5, 6 }; // PLD, WHM, RDM, THF

    // Chosen first, then one bulk rewrite and one bulk flag. The role counts follow the same order
    // as the old per-row updates, so the next card is rewritten toward the same job.
    struct HaremFlag
    {
        PoolEntry* entry{};
        uint8      job{};
        bool       rewrite{};
    };
    std::vector<HaremFlag> flags;
    for (auto* entry : open)
    {
        if (have >= cap)
        {
            break;
        }
        auto job     = cardOf.contains(entry->charId) ? cardOf[entry->charId] : entry->job;
        bool rewrite = false;
        if (job < 1 || job > 22)
        {
            const auto next = static_cast<uint32>(have + 1);
            int        role = 3;
            for (int candidate = 0; candidate < 3; ++candidate)
            {
                if (haveRole[static_cast<std::size_t>(candidate)] < keyQuota(next, static_cast<uint8>(candidate)))
                {
                    role = candidate;
                    break;
                }
            }
            job     = kRewrite[role];
            rewrite = true;
        }
        flags.push_back(HaremFlag{ entry, job, rewrite });
        ++have;
        // No rewrite: the pool job is what the old loop counted after the update. A rewrite counts the new job.
        const auto counted = keyRole(rewrite ? job : entry->job);
        if (counted < haveRole.size())
        {
            ++haveRole[counted];
        }
    }
    if (flags.empty())
    {
        return;
    }
    std::vector<HaremFlag> rewrites;
    for (const auto& flag : flags)
    {
        if (flag.rewrite)
        {
            rewrites.push_back(flag);
        }
    }
    if (!([&]
          {
              bots::BotDbTimer t;
              return db::transaction(
                  [&]()
                  {
                      if (!rewrites.empty())
                      {
                          db::executeBulk(
                              "UPDATE bot_pool SET job = ?, card_job = ? WHERE charid = ? AND key_bot = 0",
                              rewrites,
                              [](const HaremFlag& row) { return std::make_tuple(row.job, row.job, row.entry->charId); });
                      }
                      db::executeBulk(
                          "UPDATE bot_pool SET key_bot = 4 WHERE charid = ? AND key_bot = 0",
                          flags,
                          [](const HaremFlag& row) { return std::make_tuple(row.entry->charId); });
                  });
          }()))
    {
        ShowErrorFmt("bots: could not flag harem bots");
        return;
    }
    for (const auto& flag : flags)
    {
        if (flag.rewrite)
        {
            flag.entry->job = flag.job;
            notePoolCard(flag.entry->charId, flag.job);
            ShowInfoFmt("bots: harem rewrites {}'s card to job {} so she can hunt", flag.entry->name, static_cast<int>(flag.job));
        }
        flag.entry->cohort = 4;
        flag.entry->keyBot = false;
        ShowInfoFmt("bots: harem bot {} (job {} {})", flag.entry->name, static_cast<int>(flag.entry->job), static_cast<int>(flag.entry->level));
    }
}

namespace
{

constexpr std::size_t kDiaryCap    = 8;
constexpr std::size_t kPromptLines = 3;

auto whenPhrase(const int64 at) -> const char*
{
    const auto nowT  = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto thenT = static_cast<std::time_t>(at);
    std::tm    nowTm{};
    std::tm    thenTm{};
    if (localtime_r(&nowT, &nowTm) == nullptr || localtime_r(&thenT, &thenTm) == nullptr || thenT >= nowT)
    {
        return thenT >= nowT ? "earlier today" : "earlier";
    }

    if (nowTm.tm_year == thenTm.tm_year && nowTm.tm_yday == thenTm.tm_yday)
    {
        return "earlier today";
    }

    // The previous calendar day, including New Year's Day looking back at December.
    const int gap = nowTm.tm_yday - thenTm.tm_yday;
    if ((nowTm.tm_year == thenTm.tm_year && gap == 1) ||
        (nowTm.tm_year == thenTm.tm_year + 1 && nowTm.tm_yday == 0 && thenTm.tm_yday >= 364))
    {
        return "yesterday";
    }

    return "a few days ago";
}

auto parseDiary(const std::string& stored) -> std::deque<DiaryLine>
{
    std::deque<DiaryLine> lines;
    std::size_t           pos = 0;
    while (pos < stored.size())
    {
        auto end = stored.find('\n', pos);
        if (end == std::string::npos)
        {
            end = stored.size();
        }
        auto line = stored.substr(pos, end - pos);
        pos       = end + 1;
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        if (line.empty() || !std::isdigit(static_cast<unsigned char>(line.front())))
        {
            continue;
        }

        int64       at = 0;
        std::size_t i  = 0;
        while (i < line.size() && i < 18 && std::isdigit(static_cast<unsigned char>(line[i])))
        {
            at = at * 10 + (line[i] - '0');
            ++i;
        }
        if (i >= line.size() || line[i] != ' ')
        {
            continue;
        }
        auto text = line.substr(i + 1);
        if (text.empty())
        {
            continue;
        }
        lines.push_back(DiaryLine{ at, std::move(text) });
    }

    while (lines.size() > kDiaryCap)
    {
        lines.pop_front();
    }
    return lines;
}

auto formatDiary(const std::deque<DiaryLine>& diary) -> std::string
{
    std::string out;
    for (const auto& line : diary)
    {
        if (!out.empty())
        {
            out += '\n';
        }
        out += fmt::format("{} {}", line.at, line.text);
    }
    return out;
}

} // namespace

void loadDiary(Bot& bot)
{
    bot.diary.clear();
    if (const auto it = diaryStored.find(bot.charId); it != diaryStored.end())
    {
        bot.diary = parseDiary(it->second);
    }
}

void noteEvent(Bot& bot, std::string fact)
{
    for (auto& c : fact)
    {
        if (c == '\n' || c == '\r')
        {
            c = ' ';
        }
    }
    if (fact.empty())
    {
        return;
    }

    const auto at = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    bot.diary.push_back(DiaryLine{ static_cast<int64>(at), std::move(fact) });
    while (bot.diary.size() > kDiaryCap)
    {
        bot.diary.pop_front();
    }

    const auto stored        = formatDiary(bot.diary);
    diaryStored[bot.charId]  = stored;
    if (!([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("UPDATE bot_pool SET diary = ? WHERE charid = ?", stored, bot.charId);
    }()))
    {
        ShowErrorFmt("bots: could not save {}'s diary", bot.name);
    }
    else
    {
        ShowInfoFmt("bots: {} diary: {}", bot.name, bot.diary.back().text);
    }
}

auto recentEvents(const Bot& bot) -> std::string
{
    if (bot.diary.empty())
    {
        return {};
    }

    const auto start = bot.diary.size() > kPromptLines ? bot.diary.size() - kPromptLines : 0;
    std::string out;
    for (std::size_t i = start; i < bot.diary.size(); ++i)
    {
        if (!out.empty())
        {
            out += "; ";
        }
        out += fmt::format("{}, {}", whenPhrase(bot.diary[i].at), bot.diary[i].text);
    }
    return out;
}

namespace
{

constexpr int64 kAwayMin   = 60 * 60;          // an hour, or the gap is not a catch-up
constexpr int64 kAwayMax   = 3 * 24 * 60 * 60; // three days of time, and no more
constexpr uint8 kLevelCap  = 75;
// Levels per real day at level 20. Above 20 this shrinks by 20/level.
constexpr std::array<double, 3> kPerDay = { 1.0, 2.0, 4.0 }; // casual, regular, hardcore

constexpr std::array<const char*, 3> kStyleName = { "casual", "regular", "hardcore" };

constexpr std::array<const char*, 23> kJobAbbrev = {
    "",    "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
    "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
};

// Levels per day at this level: the level-20 pace, and fewer once the level is past 20.
auto levelsPerDay(const uint8 style, const uint8 level) -> double
{
    const auto base = style < kPerDay.size() ? kPerDay[style] : kPerDay[1];
    return base * 20.0 / static_cast<double>(std::max<uint8>(level, 20));
}

auto storeLastSeen(const Bot& bot, const uint32 now) -> bool
{
    if (!([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("UPDATE bot_pool SET last_seen = ? WHERE charid = ?", now, bot.charId);
    }()))
    {
        ShowErrorFmt("bots: could not store {}'s last seen time", bot.name);
        return false;
    }
    notePoolLastSeen(bot.charId, now);
    return true;
}

} // namespace

void noteLastSeen(const Bot& bot)
{
    storeLastSeen(bot, unixNow());
}

// One grant per login. last_seen is written after the exp, so a retry cannot grant it again.
// A NULL last_seen has never logged out and grants nothing.
auto catchUp(Bot& bot) -> uint8
{
    if (!catchUpOn())
    {
        return 0;
    }

    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return 0;
    }

    // refreshPoolRow ran on this login. A bot that was not in the load, and whose refresh missed, still queries.
    bool   lastSeenNull = true;
    uint32 seen         = 0;
    bool   styleNull    = true;
    uint8  style        = 1;
    if (const auto* row = poolRowOf(bot.charId))
    {
        lastSeenNull = row->lastSeenNull;
        seen         = row->lastSeen;
        styleNull    = row->playStyleNull;
        style        = row->playStyle;
    }
    else if (const auto rset = ([&]
             {
                 bots::BotDbTimer t;
                 return db::preparedStmt("SELECT last_seen, play_style FROM bot_pool WHERE charid = ?", bot.charId);
             }());
             rset && rset->next() && !rset->isNull("last_seen"))
    {
        lastSeenNull = false;
        seen         = rset->get<uint32>("last_seen");
        if (!rset->isNull("play_style"))
        {
            styleNull = false;
            style     = rset->get<uint8>("play_style");
        }
    }
    if (lastSeenNull)
    {
        return 0;
    }

    const auto now = unixNow();
    if (now < seen)
    {
        return 0;
    }
    const auto gap = static_cast<int64>(now) - static_cast<int64>(seen);
    if (gap < kAwayMin)
    {
        return 0;
    }

    // Rolled once. A later login reads the stored value.
    if (styleNull)
    {
        style = xirand::GetRandomNumber<uint8>(3);
        if (!([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("UPDATE bot_pool SET play_style = ? WHERE charid = ? AND play_style IS NULL", style, bot.charId);
        }()))
        {
            ShowErrorFmt("bots: could not store {}'s play style", bot.name);
        }
        else
        {
            notePoolPlayStyle(bot.charId, style);
        }
    }

    const auto before = PChar->GetMLevel();
    const auto capped = std::min(gap, kAwayMax);
    uint32     owed   = 0;
    if (before < kLevelCap)
    {
        const auto bar = charutils::GetExpNEXTLevel(before);
        if (bar == 0)
        {
            ShowErrorFmt("bots: no exp to the next level for {} at {}, skipping catch-up", bot.name, before);
            return 0;
        }

        auto   level     = before;
        double hoursLeft = static_cast<double>(capped) / 3600.0;
        while (hoursLeft > 1e-6 && level < kLevelCap)
        {
            const auto tnl    = charutils::GetExpNEXTLevel(level);
            const auto perDay = levelsPerDay(style, level);
            if (tnl == 0 || perDay <= 0.0)
            {
                break;
            }
            const auto hoursPerLevel = 24.0 / perDay;
            const auto take          = std::min(hoursLeft, hoursPerLevel);
            if (take + 1e-4 >= hoursPerLevel)
            {
                owed += tnl;
                ++level;
            }
            else
            {
                owed += static_cast<uint32>(static_cast<double>(tnl) * (take / hoursPerLevel));
            }
            hoursLeft -= take;
        }
    }

    uint32 spent = 0;
    // AddExperiencePoints applies at most one level per call and drops exp past the next bar, so one call per level.
    for (uint8 step = 0; owed > 0 && PChar->GetMLevel() < kLevelCap && step < kLevelCap; ++step)
    {
        const auto tnl = charutils::GetExpNEXTLevel(PChar->GetMLevel());
        if (tnl == 0)
        {
            break;
        }
        const auto grant  = std::min(owed, tnl);
        const auto level  = PChar->GetMLevel();
        // fromScripts skips map.EXP_RATE. awardRegionPoints is off: this is not a kill.
        // A dead bot still has to take the exp; the raise flag is what lets a corpse receive it.
        charutils::AddExperiencePoints(PChar->isDead(), false, true, PChar, PChar, grant);
        owed -= grant;
        spent += grant;
        if (PChar->GetMLevel() == level)
        {
            break;
        }
    }

    // Stamp before the diary write, so a failure there cannot grant this gap twice.
    storeLastSeen(bot, now);

    const auto after  = PChar->GetMLevel();
    const auto gained = after > before ? static_cast<uint8>(after - before) : 0;
    ShowInfoFmt("bots: {} was away {:.1f} hours ({}), catch-up {} exp, now level {}", bot.name, static_cast<double>(capped) / 3600.0,
                style < kStyleName.size() ? kStyleName[style] : kStyleName[1], spent, after);

    if (gained > 0)
    {
        const auto id   = static_cast<std::size_t>(PChar->GetMJob());
        const auto abbr = id < kJobAbbrev.size() && kJobAbbrev[id][0] != '\0' ? kJobAbbrev[id] : "?";
        noteEvent(bot, fmt::format("gained {} level{} while away, now {} {}", gained, gained == 1 ? "" : "s", abbr, after));
        // prepare diaries only when jobs.job rises on the same job. Stamp the job id too, so this is not also "reached level".
        bot.preparedLevel = after;
        bot.preparedJob   = PChar->jobs.job[static_cast<uint8>(PChar->GetMJob())];
        bot.preparedJobId = static_cast<uint8>(PChar->GetMJob());
    }
    return gained;
}

} // namespace bots
