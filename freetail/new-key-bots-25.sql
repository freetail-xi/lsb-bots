-- 25 key bots (key_bot = 1), level 75, for the Keystone group.
-- Jobs: 4 tanks (PLD/NIN/WAR), 5 WHM, 5 support (RDM/BRD/COR), 11 damage.
-- Names are not in new-bots-500.sql. Personality is filled in on first use;
-- characters are made at the next map server start.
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
('Roggrim', 1, 0, 0, 8, 14, 2, 0, 5, 75, 230, 1),
('Curion', 1, 0, 0, 3, 5, 0, 2, 16, 75, 241, 1),
('Chichiliru', 1, 0, 0, 6, 12, 1, 2, 3, 75, 241, 1),
('Calon', 1, 0, 0, 1, 8, 1, 1, 13, 75, 235, 1),
('Katia', 1, 0, 0, 2, 8, 0, 2, 12, 75, 241, 1),
('Luette', 1, 0, 0, 4, 0, 0, 1, 8, 75, 235, 1),
('Nininoru', 1, 0, 0, 5, 4, 1, 0, 15, 75, 230, 1),
('Elelle', 1, 0, 0, 2, 6, 1, 0, 1, 75, 230, 1),
('Celie', 1, 0, 0, 2, 15, 0, 0, 7, 75, 230, 1),
('Araude', 1, 0, 0, 4, 1, 0, 2, 6, 75, 241, 1),
('Lulururu', 1, 0, 0, 5, 7, 2, 0, 3, 75, 230, 1),
('Ririroko', 1, 0, 0, 5, 9, 2, 2, 3, 75, 241, 1),
('Jijilaru', 1, 0, 0, 6, 2, 1, 1, 7, 75, 235, 1),
('Werdun', 1, 0, 0, 8, 10, 2, 2, 3, 75, 241, 1),
('Nyyhe', 1, 0, 0, 7, 6, 0, 1, 3, 75, 235, 1),
('Brakor', 1, 0, 0, 8, 1, 0, 0, 10, 75, 230, 1),
('Shanhi', 1, 0, 0, 7, 13, 1, 1, 9, 75, 235, 1),
('Romeval', 1, 0, 0, 3, 11, 2, 2, 17, 75, 241, 1),
('Corus', 1, 0, 0, 1, 2, 0, 2, 11, 75, 241, 1),
('Mimika', 1, 0, 0, 6, 3, 1, 0, 2, 75, 230, 1),
('Yatah', 1, 0, 0, 7, 7, 1, 1, 14, 75, 235, 1),
('Celielle', 1, 0, 0, 4, 5, 0, 1, 4, 75, 235, 1),
('Pieaumont', 1, 0, 0, 3, 4, 2, 1, 19, 75, 235, 1),
('Kelett', 1, 0, 0, 1, 3, 2, 0, 5, 75, 230, 1),
('Vanri', 1, 0, 0, 7, 0, 2, 0, 10, 75, 230, 1)
ON DUPLICATE KEY UPDATE name = name; -- already in the pool: leave it alone
