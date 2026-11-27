-- 18 Famiglia bots (key_bot = 3), level 75 Tarutaru of Windurst.
-- key_bot is a cohort: 0 pool, 1 Keystone, 2 Yamato, 3 Famiglia.
-- Jobs: 3 tanks (PLD/NIN/WAR), 3 WHM, 3 support (RDM/BRD/COR), 9 damage.
-- Names are reduplicated Tarutaru style, not in the pool, Keystone, or Yamato lists.
-- Personality is filled in on first use; characters are made at the next map server start.
--
-- freetail: safe to re-run. dbtool applies this file on every database update, so:
--  * the table is created here if the map server hasn't created it yet;
--  * key_bot is added if an older bot_pool is missing it;
--  * bots that already exist are skipped and left untouched, because the server fills in
--    charid/accid/personality after the first insert and those must not be reset.
CREATE TABLE IF NOT EXISTS bot_pool (
    name        varchar(15)          NOT NULL,
    enabled     tinyint(1) unsigned  NOT NULL DEFAULT 1,
    charid      int(10) unsigned     NOT NULL DEFAULT 0,
    accid       int(10) unsigned     NOT NULL DEFAULT 0,
    race        tinyint(2) unsigned  NOT NULL DEFAULT 1,
    face        tinyint(2) unsigned  NOT NULL DEFAULT 0,
    size        tinyint(1) unsigned  NOT NULL DEFAULT 0,
    nation      tinyint(1) unsigned  NOT NULL DEFAULT 0,
    job         tinyint(2) unsigned  NOT NULL DEFAULT 1,
    level       tinyint(2) unsigned  NOT NULL DEFAULT 1,
    subjob      tinyint(2) unsigned  NULL,
    key_bot     tinyint(1) unsigned  NOT NULL DEFAULT 0,
    zone        smallint(3) unsigned NOT NULL DEFAULT 230,
    pos_x       float                NOT NULL DEFAULT 0,
    pos_y       float                NOT NULL DEFAULT 0,
    pos_z       float                NOT NULL DEFAULT 0,
    pos_rot     tinyint(3) unsigned  NOT NULL DEFAULT 0,
    personality text                 NULL,
    chattiness  tinyint(3) unsigned  NULL,
    PRIMARY KEY (name)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci;

ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS subjob tinyint(2) unsigned NULL AFTER level;
ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS key_bot tinyint(1) unsigned NOT NULL DEFAULT 0 AFTER subjob;

INSERT INTO bot_pool (name, enabled, charid, accid, race, face, size, nation, job, level, zone, key_bot) VALUES
('Titinamu', 1, 0, 0, 5, 0, 1, 2, 11, 75, 241, 3),
('Ganegane', 1, 0, 0, 5, 4, 1, 2, 7, 75, 241, 3),
('Dipadapa', 1, 0, 0, 6, 11, 1, 2, 6, 75, 241, 3),
('Dipudapu', 1, 0, 0, 6, 1, 0, 2, 3, 75, 241, 3),
('Tepetepe', 1, 0, 0, 5, 7, 1, 2, 14, 75, 241, 3),
('Sasanopo', 1, 0, 0, 5, 8, 2, 2, 17, 75, 241, 3),
('Mugamuga', 1, 0, 0, 5, 6, 0, 2, 13, 75, 241, 3),
('Kokutuku', 1, 0, 0, 6, 9, 1, 2, 5, 75, 241, 3),
('Diyoyoyo', 1, 0, 0, 5, 15, 2, 2, 15, 75, 241, 3),
('Yayabuku', 1, 0, 0, 6, 1, 2, 2, 3, 75, 241, 3),
('Tiyotiyo', 1, 0, 0, 5, 14, 2, 2, 1, 75, 241, 3),
('Sosopune', 1, 0, 0, 6, 2, 2, 2, 9, 75, 241, 3),
('Woramara', 1, 0, 0, 6, 3, 0, 2, 8, 75, 241, 3),
('Bitugatu', 1, 0, 0, 5, 12, 0, 2, 4, 75, 241, 3),
('Fubipubi', 1, 0, 0, 6, 13, 0, 2, 10, 75, 241, 3),
('Rarawape', 1, 0, 0, 5, 5, 1, 2, 3, 75, 241, 3),
('Kogukogu', 1, 0, 0, 6, 0, 0, 2, 12, 75, 241, 3),
('Dozumizu', 1, 0, 0, 6, 10, 2, 2, 2, 75, 241, 3)
ON DUPLICATE KEY UPDATE name = name; -- already in the pool: leave it alone
