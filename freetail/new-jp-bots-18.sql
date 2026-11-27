-- 18 JP bots (key_bot = 2), level 75, for the Yamato group.
-- key_bot is a cohort: 0 pool, 1 Keystone, 2 JP.
-- Jobs: 3 tanks (PLD/NIN/WAR), 3 WHM, 3 support (RDM/BRD/COR), 9 damage.
-- Names are Japanese-style romanization, not in new-bots-500.sql or new-key-bots-25.sql.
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
('Kazuno', 1, 0, 0, 5, 10, 0, 2, 6, 75, 241, 2),
('Asuna', 1, 0, 0, 2, 4, 0, 1, 1, 75, 235, 2),
('Yuuho', 1, 0, 0, 3, 1, 2, 0, 14, 75, 230, 2),
('Hanata', 1, 0, 0, 1, 0, 2, 0, 7, 75, 230, 2),
('Asue', 1, 0, 0, 4, 6, 1, 0, 11, 75, 230, 2),
('Suzuka', 1, 0, 0, 1, 2, 0, 2, 2, 75, 241, 2),
('Reiru', 1, 0, 0, 7, 12, 2, 2, 5, 75, 241, 2),
('Zenji', 1, 0, 0, 5, 13, 1, 1, 8, 75, 235, 2),
('Hanaho', 1, 0, 0, 3, 15, 1, 0, 3, 75, 230, 2),
('Rikura', 1, 0, 0, 6, 14, 1, 1, 17, 75, 235, 2),
('Tomoho', 1, 0, 0, 2, 8, 0, 0, 9, 75, 230, 2),
('Meina', 1, 0, 0, 7, 9, 1, 1, 4, 75, 235, 2),
('Zeni', 1, 0, 0, 3, 0, 2, 2, 3, 75, 241, 2),
('Fumira', 1, 0, 0, 8, 11, 2, 1, 13, 75, 235, 2),
('Natsune', 1, 0, 0, 2, 3, 0, 2, 10, 75, 241, 2),
('Sayomu', 1, 0, 0, 4, 1, 2, 1, 15, 75, 235, 2),
('Sayomi', 1, 0, 0, 6, 5, 0, 2, 12, 75, 241, 2),
('Akichi', 1, 0, 0, 8, 7, 1, 0, 3, 75, 230, 2)
ON DUPLICATE KEY UPDATE name = name; -- already in the pool: leave it alone
