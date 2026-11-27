-- Read-only. Run on the test database before applying new-windy-bots-18.sql.
-- Any row is one of the 18 Famiglia names already used in chars or bot_pool.
-- An empty result is safe to apply.
SELECT 'chars' AS source, charname AS name FROM chars WHERE charname IN ('Titinamu', 'Ganegane', 'Dipadapa', 'Dipudapu', 'Tepetepe', 'Sasanopo', 'Mugamuga', 'Kokutuku', 'Diyoyoyo', 'Yayabuku', 'Tiyotiyo', 'Sosopune', 'Woramara', 'Bitugatu', 'Fubipubi', 'Rarawape', 'Kogukogu', 'Dozumizu')
UNION ALL
SELECT 'bot_pool', name FROM bot_pool WHERE name IN ('Titinamu', 'Ganegane', 'Dipadapa', 'Dipudapu', 'Tepetepe', 'Sasanopo', 'Mugamuga', 'Kokutuku', 'Diyoyoyo', 'Yayabuku', 'Tiyotiyo', 'Sosopune', 'Woramara', 'Bitugatu', 'Fubipubi', 'Rarawape', 'Kogukogu', 'Dozumizu')
ORDER BY name;
