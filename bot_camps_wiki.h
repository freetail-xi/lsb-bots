// CAMP_TABLE_WIKI: party camps for levels 10-75 from Campsitarus (campsitarus.blogspot.com, standard and alternate camps;
// owner, 2026-12-17: "Use Campsitarus instead", replacing FFXIclopedia "Party Areas and Levels"). The list as read is
// JOB_CAMPTABLE_CAMPSITARUS.md (not committed). "Wiki row" in the code is a kWikiCamps row; the names stay from the first
// source. No server types, so tests/camptable_test.cc compiles with -I. only.
//
// Each Campsitarus camp (zone + mobs) is split into level-coherent tiers, one row each. Targets are this server's mob
// template names in that zone (data/zones/<zone>/mobs.yaml, normal templates with a placed spawn); kWikiTargetLevels
// keeps each target's server spawn levels. Band (review round): a party level L is in a row's lo..hi when EVERY target of
// the row has spawn levels inside the full party's window at L, [firstAt(L, Very Tough), firstAt(L, Incredibly Tough)]
// (bot_prey_window.h conWindow Full, exp_difficulty_curve, base exp table). A target whose whole span fit was asked
// first; spans of 3-5 levels against a 1-2 level window left 2 rows, so a span only has to overlap the window. Tiers:
// targets sorted by level, a target joins the tier while the shared band stays non-empty. hi is cut at 75. The guide's
// own numbers only gave the order. The prey window, wipe marks, step-up and every other check still apply per mob.
// Level 34 has no row (the kCamps fallback covers it).
//
// Skipped (NOTES lists each): no mob listed; Elshimo (Yuhtunga, Yhoator, Den of Rancor, Sea Serpent Grotto: the module
// never gets the Kazham Airship Pass); Aht Urhgan (Wajaom, Bhaflau, Caedarva, Aydeewa, Mount Zhayolm, Mamook: no
// Boarding Permit); [S] zones (past: not a party walk); Tavnazia (Misareaux, Lufaise: no zone line from the mainland);
// Sky (Ru'Aun); Purgonorgo Isle (manaclipper); King Ranperre's Tomb Dire Bat / Armet Beetle (only Locus 133-137 spawns); King Ranperre's Tomb Undead
// (Spartoi, 4 spawns: review round).
#pragma once

#include "bot_camps_list.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace bots::camps
{

// The levels CAMP_TABLE_WIKI applies to. Outside them the party pick is kCamps as before.
inline constexpr int kWikiLevelLo = 10;
inline constexpr int kWikiLevelHi = 75;

inline constexpr std::array<Camp, 74> kWikiCamps{ {
    // Campsitarus standard 9-11 Valkurm Dunes: Hill Lizard. Server: Hill_Lizard 15-19 x42. Each in VT..IT for a full party at 9-14
    Camp{ 103, 9, 14, "Hill_Lizard" },
    // Campsitarus standard 13-16 Valkurm Dunes: Snipper, Damselfly. Server: Snipper 18-22 x49, Damselfly 20-23 x53. Each in VT..IT for a full party at 14-17
    Camp{ 103, 14, 17, "Snipper,Damselfly" },
    // Campsitarus standard 14-18 Korroloka Tunnel: Land Worm. Server: Land_Worm_Korroloka 20-25 x37. Each in VT..IT for a full party at 14-20
    Camp{ 173, 14, 20, "Land_Worm_Korroloka" },
    // Campsitarus standard 16-19 Valkurm Dunes: Goblin, Beach Pugil (tier 1/2). Server: Goblin_Ambusher 17-20 x12, Goblin_Bounty_Hunter 17-20 x12, Goblin_Butcher 17-20 x10, Goblin_Tinkerer 17-20 x8, Goblin_Digger_far 19-20 x1. Each in VT..IT for a full party at 13-15
    Camp{ 103, 13, 15, "Goblin_Ambusher,Goblin_Bounty_Hunter,Goblin_Butcher,Goblin_Tinkerer,Goblin_Digger_far" },
    // Campsitarus standard 16-19 Valkurm Dunes: Goblin, Beach Pugil (tier 2/2). Server: Goblin_Gambler 22-25 x20, Goblin_Leecher 22-25 x21, Goblin_Mugger 22-25 x20, Beach_Pugil 23-26 x12. Each in VT..IT for a full party at 17-20
    Camp{ 103, 17, 20, "Goblin_Gambler,Goblin_Leecher,Goblin_Mugger,Beach_Pugil" },
    // Campsitarus standard 18-21 Sauromugue Champaign: Diving Beetle. Server: Diving_Beetle 27-28 x17. Each in VT..IT for a full party at 21-23
    Camp{ 120, 21, 23, "Diving_Beetle" },
    // Campsitarus standard 19-22 Qufim Island: Land Worm, Clipper. Server: Land_Worm_Qufim 26-27 x18, Clipper 28-29 x62. Each in VT..IT for a full party at 22-22
    Camp{ 126, 22, 22, "Land_Worm_Qufim,Clipper" },
    // Campsitarus standard 21-23 Qufim Island: Clipper, Greater Pugil, Gigas. Server: Clipper 28-29 x62, Greater_Pugil_QI 28-29 x20, Giant_Ascetic 29-30 x13, Giant_Hunter 29-30 x13, Giant_Ranger 29-30 x13, Giant_Trapper 29-30 x13. Each in VT..IT for a full party at 23-24
    Camp{ 126, 23, 24, "Clipper,Greater_Pugil_QI,Giant_Ascetic,Giant_Hunter,Giant_Ranger,Giant_Trapper" },
    // Campsitarus standard 20-23 Lower Delkfutt's Tower: Goblins, Gigas (tier 1/2). Server: Goblin_Gambler 27-30 x14, Goblin_Leecher 27-30 x14, Goblin_Mugger 27-30 x14, Giant_Gatekeeper 28-30 x20, Giant_Guard 28-30 x20, Giant_Lobber 28-30 x20, Giant_Sentry 28-30 x20. Each in VT..IT for a full party at 22-25
    Camp{ 184, 22, 25, "Goblin_Gambler,Goblin_Leecher,Goblin_Mugger,Giant_Gatekeeper,Giant_Guard,Giant_Lobber,Giant_Sentry" },
    // Campsitarus standard 20-23 Lower Delkfutt's Tower: Goblins, Gigas (tier 2/2). Server: Gigas_Butcher 34-35 x2, Gigas_Hallwatcher 34-35 x2, Gigas_Punisher 34-35 x2, Gigas_Sculptor 34-35 x2. Each in VT..IT for a full party at 28-30
    Camp{ 184, 28, 30, "Gigas_Butcher,Gigas_Hallwatcher,Gigas_Punisher,Gigas_Sculptor" },
    // Campsitarus standard 29-31 Sauromugue Champaign: Evil Weapon. Server: Evil_Weapon 37-38 x10. Each in VT..IT for a full party at 32-33
    Camp{ 120, 32, 33, "Evil_Weapon" },
    // Campsitarus standard 35-38 Crawler's Nest: Worker Crawler. Server: Worker_Crawler_CN 40-44 x21. Each in VT..IT for a full party at 35-39
    Camp{ 197, 35, 39, "Worker_Crawler_CN" },
    // Campsitarus standard 37-40 Crawler's Nest: Nest Beetle. Server: Nest_Beetle 45-47 x7. Each in VT..IT for a full party at 40-42
    Camp{ 197, 40, 42, "Nest_Beetle" },
    // Campsitarus standard 38-41 Gustav Tunnel: Bat, Hawker, Goblin. Server: Hell_Bat 44-48 x4, Hawker 45-48 x11, Goblin_Poacher 46-49 x5, Goblin_Reaper 46-49 x4, Goblin_Robber 46-49 x5, Greater_Gaylas 46-49 x6. Each in VT..IT for a full party at 41-43
    Camp{ 212, 41, 43, "Hell_Bat,Hawker,Goblin_Poacher,Goblin_Reaper,Goblin_Robber,Greater_Gaylas" },
    // Campsitarus standard 40-43 Crawler's Nest: Soldier Crawler, Hornfly (tier 1/2). Server: Soldier_Crawler 47-49 x10. Each in VT..IT for a full party at 42-44
    Camp{ 197, 42, 44, "Soldier_Crawler" },
    // Campsitarus standard 40-43 Crawler's Nest: Soldier Crawler, Hornfly (tier 2/2). Server: Hornfly 51-53 x8. Each in VT..IT for a full party at 46-47
    Camp{ 197, 46, 47, "Hornfly" },
    // Campsitarus standard 41-44 Western Altepa Desert: Desert Beetle. Server: Desert_Beetle 47-51 x100. Each in VT..IT for a full party at 42-45
    Camp{ 125, 42, 45, "Desert_Beetle" },
    // Campsitarus standard 45-48 Crawler's Nest: Rumble Crawler. Server: Rumble_Crawler 53-55 x6. Each in VT..IT for a full party at 47-49
    Camp{ 197, 47, 49, "Rumble_Crawler" },
    // Campsitarus standard 48-51 Quicksand Caves: Helm Beetle, Antica. Server: Helm_Beetle 51-58 x35, Antican_Hastatus 52-59 x46, Antican_Princeps 52-59 x50, Antican_Signifer 52-59 x47. Each in VT..IT for a full party at 46-52
    Camp{ 208, 46, 52, "Helm_Beetle,Antican_Hastatus,Antican_Princeps,Antican_Signifer" },
    // Campsitarus standard 52-55 Kuftal Tunnel: Robber Crab. Server: Robber_Crab 60-63 x61. Each in VT..IT for a full party at 53-56
    Camp{ 174, 53, 56, "Robber_Crab" },
    // Campsitarus alternate 12-14 Meriphataud Mountains: Hill Lizard. Server: Hill_Lizard 21-22 x46. Each in VT..IT for a full party at 15-17
    Camp{ 119, 15, 17, "Hill_Lizard" },
    // Campsitarus alternate 12-14 Maze of Shakhrami: Maze Maker. Server: Maze_Maker 18-21 x20. Each in VT..IT for a full party at 12-16
    Camp{ 198, 12, 16, "Maze_Maker" },
    // Campsitarus alternate 12-14 Buburimu Peninsula: Snipper. Server: Snipper 19-22 x18. Each in VT..IT for a full party at 13-17
    Camp{ 118, 13, 17, "Snipper" },
    // Campsitarus alternate 14-16 Buburimu Peninsula: Bull Dhalmel. Server: Bull_Dhalmel 21-24 x47. Each in VT..IT for a full party at 15-19
    Camp{ 118, 15, 19, "Bull_Dhalmel" },
    // Campsitarus alternate 16-19 Buburimu Peninsula: Goblin, Shoal Pugil (tier 1/2). Server: Goblin_Ambusher 17-20 x13, Goblin_Bounty_Hunter 17-20 x17, Goblin_Butcher 17-20 x14, Goblin_Tinkerer 17-20 x14, Goblin_Digger_far 20-21 x1. Each in VT..IT for a full party at 14-15
    Camp{ 118, 14, 15, "Goblin_Ambusher,Goblin_Bounty_Hunter,Goblin_Butcher,Goblin_Tinkerer,Goblin_Digger_far" },
    // Campsitarus alternate 16-19 Buburimu Peninsula: Goblin, Shoal Pugil (tier 2/2). Server: Goblin_Gambler 22-25 x14, Goblin_Leecher 22-25 x14, Goblin_Mugger 22-25 x14, Shoal_Pugil_3608 24-27 x11. Each in VT..IT for a full party at 18-20
    Camp{ 118, 18, 20, "Goblin_Gambler,Goblin_Leecher,Goblin_Mugger,Shoal_Pugil_3608" },
    // Campsitarus alternate 21-23 Carpenters' Landing: Diving Beetle, Shrieker. Server: Diving_Beetle 27-30 x24, Shrieker_Carpenters_Landing 28-31 x12. Each in VT..IT for a full party at 22-25
    Camp{ 2, 22, 25, "Diving_Beetle,Shrieker_Carpenters_Landing" },
    // Campsitarus alternate 23-25 Korroloka Tunnel: Clipper, Greater Pugil. Server: Clipper 29-32 x28, Greater_Pugil_KT_GM 30-33 x25. Each in VT..IT for a full party at 24-27
    Camp{ 173, 24, 27, "Clipper,Greater_Pugil_KT_GM" },
    // Campsitarus alternate 28-31 Bibiki Bay: Marine Dhalmel, Raven. Server: Marine_Dhalmel 34-37 x7, Raven 36-38 x5. Each in VT..IT for a full party at 30-32
    Camp{ 4, 30, 32, "Marine_Dhalmel,Raven" },
    // Campsitarus alternate 29-31 Rolanberry Fields: Evil Weapon. Server: Evil_Weapon 37-38 x11. Each in VT..IT for a full party at 32-33
    Camp{ 110, 32, 33, "Evil_Weapon" },
    // Campsitarus alternate 33-36 Behemoth's Dominion: Lesser Gaylas, Greater Gayla (tier 1/2). Server: Lesser_Gaylas 41-42 x7. Each in VT..IT for a full party at 36-37
    Camp{ 127, 36, 37, "Lesser_Gaylas" },
    // Campsitarus alternate 33-36 Behemoth's Dominion: Lesser Gaylas, Greater Gayla (tier 2/2). Server: Greater_Gayla 43-44 x6. Each in VT..IT for a full party at 38-39
    Camp{ 127, 38, 39, "Greater_Gayla" },
    // Campsitarus alternate 34-36 Eldieme Necropolis: Gazer. Server: Gazer 41-43 x11. Each in VT..IT for a full party at 36-38
    Camp{ 195, 36, 38, "Gazer" },
    // Campsitarus alternate 34-38 Sanctuary of Zi'Tah: Lesser Gaylas, Ogrefly. Server: Lesser_Gaylas 39-42 x50, Ogrefly 41-44 x45. Each in VT..IT for a full party at 36-37
    Camp{ 121, 36, 37, "Lesser_Gaylas,Ogrefly" },
    // Campsitarus alternate 42-44 Crawler's Nest: Labyrinth Lizard. Server: Labyrinth_Lizard_CN 49-51 x12. Each in VT..IT for a full party at 44-45
    Camp{ 197, 44, 45, "Labyrinth_Lizard_CN" },
    // Campsitarus alternate 43-46 Labyrinth of Onzozo: Cockatrice. Server: Cockatrice 50-53 x24. Each in VT..IT for a full party at 45-47
    Camp{ 213, 45, 47, "Cockatrice" },
    // Campsitarus alternate 45-47 Bostaunieux Oubliette: Funnel Bat. Server: Funnel_Bats_BO 52-55 x19. Each in VT..IT for a full party at 46-49
    Camp{ 167, 46, 49, "Funnel_Bats_BO" },
    // Campsitarus alternate 47-50 Crawler's Nest: Dragonfly. Server: Dragonfly_CN 55-58 x6. Each in VT..IT for a full party at 49-52
    Camp{ 197, 49, 52, "Dragonfly_CN" },
    // Campsitarus alternate 50-53 The Boyahda Tree: Bark Spider. Server: Bark_Spider 60-63 x30. Each in VT..IT for a full party at 53-56
    Camp{ 153, 53, 56, "Bark_Spider" },
    // Campsitarus alternate 52-55 Uleguerand Range: Variable Hare, Uleguerand Tiger. Server: Variable_Hare 58-61 x34, Uleguerand_Tiger 61-63 x14. Each in VT..IT for a full party at 54-55
    Camp{ 5, 54, 55, "Variable_Hare,Uleguerand_Tiger" },
    // Campsitarus alternate 53-55 Ro'Maeve: 1st-tier Weapons. Server: Killing_Weapon 60-64 x21, Ominous_Weapon 61-65 x19. Each in VT..IT for a full party at 54-57
    Camp{ 122, 54, 57, "Killing_Weapon,Ominous_Weapon" },
    // Campsitarus alternate 53-56 The Boyahda Tree: Robber Crab. Server: Robber_Crab 62-66 x18. Each in VT..IT for a full party at 55-59
    Camp{ 153, 55, 59, "Robber_Crab" },
    // Campsitarus alternate 56-58 Attohwa Chasm: Monarch Ogrefly. Server: Monarch_Ogrefly 65-67 x25. Each in VT..IT for a full party at 57-60
    Camp{ 7, 57, 60, "Monarch_Ogrefly" },
    // Campsitarus alternate 56-59 Gustav Tunnel: Robber Crab, Goblin. Server: Goblin_Alchemist 65-68 x3, Goblin_Mercenary 65-68 x4, Goblin_Shepherd 65-68 x5, Robber_Crab 65-68 x15. Each in VT..IT for a full party at 57-61
    Camp{ 212, 57, 61, "Goblin_Alchemist,Goblin_Mercenary,Goblin_Shepherd,Robber_Crab" },
    // Campsitarus alternate 56-60 Cape Teriggan: Robber Crab, Velociraptor, Terror Pugil. Server: Robber_Crab 64-67 x31, Velociraptor 66-69 x54, Terror_Pugil 66-70 x8. Each in VT..IT for a full party at 58-60
    Camp{ 113, 58, 60, "Robber_Crab,Velociraptor,Terror_Pugil" },
    // Campsitarus alternate 56-60 Kuftal Tunnel: Deinonychus. Server: Deinonychus 65-68 x26. Each in VT..IT for a full party at 57-61
    Camp{ 174, 57, 61, "Deinonychus" },
    // Campsitarus alternate 58-61 Valley of Sorrows: Velociraptor. Server: Velociraptor 66-69 x16. Each in VT..IT for a full party at 58-62
    Camp{ 128, 58, 62, "Velociraptor" },
    // Campsitarus alternate 59-63 Monastic Cavern: Orc (tier 1/3). Server: Orcish_Bowshooter 42-46 x8, Orcish_Footsoldier 43-47 x8, Orcish_Gladiator 44-48 x8, Orcish_Trooper 45-49 x8. Each in VT..IT for a full party at 40-41
    Camp{ 150, 40, 41, "Orcish_Bowshooter,Orcish_Footsoldier,Orcish_Gladiator,Orcish_Trooper" },
    // Campsitarus alternate 59-63 Monastic Cavern: Orc (tier 2/3). Server: Orcish_Veteran 52-56 x20, Orcish_Predator 53-57 x20, Orcish_Zerker 54-58 x20, Orcish_Warchief 55-59 x20. Each in VT..IT for a full party at 49-50
    Camp{ 150, 49, 50, "Orcish_Veteran,Orcish_Predator,Orcish_Zerker,Orcish_Warchief" },
    // Campsitarus alternate 59-63 Monastic Cavern: Orc (tier 3/3). Server: Orcish_Farkiller 62-72 x17, Orcish_Dreadnought 63-72 x18, Orcish_Champion 64-72 x16, Orcish_Dragoon 65-72 x15, Orcish_Protector 70-72 x4. Each in VT..IT for a full party at 62-65
    Camp{ 150, 62, 65, "Orcish_Farkiller,Orcish_Dreadnought,Orcish_Champion,Orcish_Dragoon,Orcish_Protector" },
    // Campsitarus alternate 59-63 Uleguerand Range: Nival Raptor. Server: Nival_Raptor 68-70 x23. Each in VT..IT for a full party at 60-63
    Camp{ 5, 60, 63, "Nival_Raptor" },
    // Campsitarus alternate 60-63 Attohwa Chasm: Tracker Antlion. Server: Tracker_Antlion 70-73 x21. Each in VT..IT for a full party at 62-66
    Camp{ 7, 62, 66, "Tracker_Antlion" },
    // Campsitarus alternate 60-63 Labyrinth of Onzozo: Torama. Server: Torama 70-73 x17. Each in VT..IT for a full party at 62-66
    Camp{ 213, 62, 66, "Torama" },
    // Campsitarus alternate 60-63 Quicksand Caves: Antica. Server: Antican_Aedilis 62-72 x25, Antican_Antesignanus 62-72 x28, Antican_Quaestor 62-72 x29, Antican_Triarius 62-72 x28. Each in VT..IT for a full party at 55-65
    Camp{ 208, 55, 65, "Antican_Aedilis,Antican_Antesignanus,Antican_Quaestor,Antican_Triarius" },
    // Campsitarus alternate 61-64 Bibiki Bay: Tragopan. Server: Tragopan 71-73 x8. Each in VT..IT for a full party at 63-66
    Camp{ 4, 63, 66, "Tragopan" },
    // Campsitarus alternate 62-64 Cape Teriggan: Sand Cockatrice. Server: Sand_Cockatrice 71-74 x52. Each in VT..IT for a full party at 63-67
    Camp{ 113, 63, 67, "Sand_Cockatrice" },
    // Campsitarus alternate 62-65 The Boyahda Tree: Processionaire. Server: Processionaire 72-75 x21. Each in VT..IT for a full party at 64-68
    Camp{ 153, 64, 68, "Processionaire" },
    // Campsitarus alternate 63-65 Uleguerand Range: Demon, Fachan, Tyrannotaur. Server: Tyrannotaur 72-75 x8, Fachan 73-75 x7, Dread_Demon_UR 75-77 x2, Gore_Demon_UR 75-77 x2, Judicator_Demon_UR 75-77 x2, Stygian_Demon_UR 75-77 x2. Each in VT..IT for a full party at 67-68
    Camp{ 5, 67, 68, "Tyrannotaur,Fachan,Dread_Demon_UR,Gore_Demon_UR,Judicator_Demon_UR,Stygian_Demon_UR" },
    // Campsitarus alternate 63-66 The Boyahda Tree: Steelshell. Server: Steelshell 73-76 x6, Steelshell_2 73-76 x12. Each in VT..IT for a full party at 65-69
    Camp{ 153, 65, 69, "Steelshell,Steelshell_2" },
    // Campsitarus alternate 65-68 The Boyahda Tree: Elder Goobbue. Server: Elder_Goobbue 74-77 x30. Each in VT..IT for a full party at 66-70
    Camp{ 153, 66, 70, "Elder_Goobbue" },
    // Campsitarus alternate 65-67 / 68-71 Bibiki Bay: Catoblepas, 1st- and 2nd-tier Hobgoblins (one tier here) (tier 1/2). Server: Hobgoblin_Animalier 72-74 x3, Hobgoblin_Fascinator 72-74 x3, Hobgoblin_Martialist 72-74 x3, Hobgoblin_Venerer 72-74 x3. Each in VT..IT for a full party at 64-67
    Camp{ 4, 64, 67, "Hobgoblin_Animalier,Hobgoblin_Fascinator,Hobgoblin_Martialist,Hobgoblin_Venerer" },
    // Campsitarus alternate 65-67 / 68-71 Bibiki Bay: Catoblepas, 1st- and 2nd-tier Hobgoblins (one tier here) (tier 2/2). Server: Catoblepas 76-77 x9. Each in VT..IT for a full party at 68-70
    Camp{ 4, 68, 70, "Catoblepas" },
    // Campsitarus alternate 66-69 The Boyahda Tree: Darter. Server: Darter 75-78 x8. Each in VT..IT for a full party at 67-71
    Camp{ 153, 67, 71, "Darter" },
    // Campsitarus alternate 66-69 Gustav Tunnel: Skeletons (tier 1/2). Server: Doom_Mage 65-67 x4, Doom_Soldier 65-67 x7. Each in VT..IT for a full party at 57-60
    Camp{ 212, 57, 60, "Doom_Mage,Doom_Soldier" },
    // Campsitarus alternate 66-69 Gustav Tunnel: Skeletons (tier 2/2). Server: Doom_Guard 75-77 x22, Doom_Warlock 76-78 x23. Each in VT..IT for a full party at 68-70
    Camp{ 212, 68, 70, "Doom_Guard,Doom_Warlock" },
    // Campsitarus alternate 67-70 Cape Teriggan: Greater Manticore. Server: Greater_Manticore 76-79 x25. Each in VT..IT for a full party at 68-72
    Camp{ 113, 68, 72, "Greater_Manticore" },
    // Campsitarus alternate 67-70 Dragon's Aery: Bark Tarantula, Darter. Server: Darter 76-79 x11, Bark_Tarantula 77-80 x12. Each in VT..IT for a full party at 69-72
    Camp{ 154, 69, 72, "Darter,Bark_Tarantula" },
    // Campsitarus alternate 67-71 Kuftal Tunnel: Ovinnik, Greater Cockatrice. Server: Ovinnik 77-79 x12, Greater_Cockatrice 78-80 x8. Each in VT..IT for a full party at 70-72
    Camp{ 174, 70, 72, "Ovinnik,Greater_Cockatrice" },
    // Campsitarus alternate 69-72 Ro'Maeve: 2nd-tier Weapons. Server: Apocalyptic_Weapon 78-80 x33, Infernal_Weapon 79-81 x30. Each in VT..IT for a full party at 71-73
    Camp{ 122, 71, 73, "Apocalyptic_Weapon,Infernal_Weapon" },
    // Campsitarus alternate 70-75 Uleguerand Range: King Buffalo. Server: King_Buffalo 79-82 x6. Each in VT..IT for a full party at 71-75
    Camp{ 5, 71, 75, "King_Buffalo" },
    // Campsitarus alternate 73-75 Uleguerand Range: Kindred, Smolenkos, Molech. Server: Molech 79-82 x8, Smolenkos 80-82 x7, Kindred_Black_Mage_UR 81-84 x7, Kindred_Dark_Knight_UR 81-84 x7, Kindred_Summoner_UR 81-84 x7, Kindred_Warrior_UR 81-84 x7. Each in VT..IT for a full party at 73-75
    Camp{ 5, 73, 75, "Molech,Smolenkos,Kindred_Black_Mage_UR,Kindred_Dark_Knight_UR,Kindred_Summoner_UR,Kindred_Warrior_UR" },
    // The next three are not Campsitarus rows (owner, Dec 21; bot_band_camps.h). Hidden unless their switch is on.
    // QUFIM_BAND_CAMPS. Server: Acrophies 33-34 x18. In VT..IT for a full party at 27-29
    Camp{ 126, 27, 29, "Acrophies" },
    // DELKFUTT_BAND_CAMPS. Server: Bogy_LDT 30-32 x11. In VT..IT for a full party at 24-27; 24-25 are the Goblin / Gigas row above
    Camp{ 184, 26, 27, "Bogy_LDT" },
    // DELKFUTT_TOUGH_26 (owner card, Dec 22). Server: Goblin_* 27-30, Giant_* 28-30. Tough for a party at 26, below the
    // VT..IT rule of every other row; level 26 only
    Camp{ 184, 26, 26, "Goblin_Gambler,Goblin_Leecher,Goblin_Mugger,Giant_Gatekeeper,Giant_Guard,Giant_Lobber,Giant_Sentry" },
} };

// Each kWikiCamps target's server spawn levels (min of its spawn level lows, max of the highs). row: kWikiCamps index.
// tests/camptable_test.cc checks every row's band against these.
struct TargetLevels
{
    uint16_t         row;
    std::string_view name;
    uint8_t          lo;
    uint8_t          hi;
};

inline constexpr std::array<TargetLevels, 161> kWikiTargetLevels{ {
    TargetLevels{ 0, "Hill_Lizard", 15, 19 },
    TargetLevels{ 1, "Snipper", 18, 22 },
    TargetLevels{ 1, "Damselfly", 20, 23 },
    TargetLevels{ 2, "Land_Worm_Korroloka", 20, 25 },
    TargetLevels{ 3, "Goblin_Ambusher", 17, 20 },
    TargetLevels{ 3, "Goblin_Bounty_Hunter", 17, 20 },
    TargetLevels{ 3, "Goblin_Butcher", 17, 20 },
    TargetLevels{ 3, "Goblin_Tinkerer", 17, 20 },
    TargetLevels{ 3, "Goblin_Digger_far", 19, 20 },
    TargetLevels{ 4, "Goblin_Gambler", 22, 25 },
    TargetLevels{ 4, "Goblin_Leecher", 22, 25 },
    TargetLevels{ 4, "Goblin_Mugger", 22, 25 },
    TargetLevels{ 4, "Beach_Pugil", 23, 26 },
    TargetLevels{ 5, "Diving_Beetle", 27, 28 },
    TargetLevels{ 6, "Land_Worm_Qufim", 26, 27 },
    TargetLevels{ 6, "Clipper", 28, 29 },
    TargetLevels{ 7, "Clipper", 28, 29 },
    TargetLevels{ 7, "Greater_Pugil_QI", 28, 29 },
    TargetLevels{ 7, "Giant_Ascetic", 29, 30 },
    TargetLevels{ 7, "Giant_Hunter", 29, 30 },
    TargetLevels{ 7, "Giant_Ranger", 29, 30 },
    TargetLevels{ 7, "Giant_Trapper", 29, 30 },
    TargetLevels{ 8, "Goblin_Gambler", 27, 30 },
    TargetLevels{ 8, "Goblin_Leecher", 27, 30 },
    TargetLevels{ 8, "Goblin_Mugger", 27, 30 },
    TargetLevels{ 8, "Giant_Gatekeeper", 28, 30 },
    TargetLevels{ 8, "Giant_Guard", 28, 30 },
    TargetLevels{ 8, "Giant_Lobber", 28, 30 },
    TargetLevels{ 8, "Giant_Sentry", 28, 30 },
    TargetLevels{ 9, "Gigas_Butcher", 34, 35 },
    TargetLevels{ 9, "Gigas_Hallwatcher", 34, 35 },
    TargetLevels{ 9, "Gigas_Punisher", 34, 35 },
    TargetLevels{ 9, "Gigas_Sculptor", 34, 35 },
    TargetLevels{ 10, "Evil_Weapon", 37, 38 },
    TargetLevels{ 11, "Worker_Crawler_CN", 40, 44 },
    TargetLevels{ 12, "Nest_Beetle", 45, 47 },
    TargetLevels{ 13, "Hell_Bat", 44, 48 },
    TargetLevels{ 13, "Hawker", 45, 48 },
    TargetLevels{ 13, "Goblin_Poacher", 46, 49 },
    TargetLevels{ 13, "Goblin_Reaper", 46, 49 },
    TargetLevels{ 13, "Goblin_Robber", 46, 49 },
    TargetLevels{ 13, "Greater_Gaylas", 46, 49 },
    TargetLevels{ 14, "Soldier_Crawler", 47, 49 },
    TargetLevels{ 15, "Hornfly", 51, 53 },
    TargetLevels{ 16, "Desert_Beetle", 47, 51 },
    TargetLevels{ 17, "Rumble_Crawler", 53, 55 },
    TargetLevels{ 18, "Helm_Beetle", 51, 58 },
    TargetLevels{ 18, "Antican_Hastatus", 52, 59 },
    TargetLevels{ 18, "Antican_Princeps", 52, 59 },
    TargetLevels{ 18, "Antican_Signifer", 52, 59 },
    TargetLevels{ 19, "Robber_Crab", 60, 63 },
    TargetLevels{ 20, "Hill_Lizard", 21, 22 },
    TargetLevels{ 21, "Maze_Maker", 18, 21 },
    TargetLevels{ 22, "Snipper", 19, 22 },
    TargetLevels{ 23, "Bull_Dhalmel", 21, 24 },
    TargetLevels{ 24, "Goblin_Ambusher", 17, 20 },
    TargetLevels{ 24, "Goblin_Bounty_Hunter", 17, 20 },
    TargetLevels{ 24, "Goblin_Butcher", 17, 20 },
    TargetLevels{ 24, "Goblin_Tinkerer", 17, 20 },
    TargetLevels{ 24, "Goblin_Digger_far", 20, 21 },
    TargetLevels{ 25, "Goblin_Gambler", 22, 25 },
    TargetLevels{ 25, "Goblin_Leecher", 22, 25 },
    TargetLevels{ 25, "Goblin_Mugger", 22, 25 },
    TargetLevels{ 25, "Shoal_Pugil_3608", 24, 27 },
    TargetLevels{ 26, "Diving_Beetle", 27, 30 },
    TargetLevels{ 26, "Shrieker_Carpenters_Landing", 28, 31 },
    TargetLevels{ 27, "Clipper", 29, 32 },
    TargetLevels{ 27, "Greater_Pugil_KT_GM", 30, 33 },
    TargetLevels{ 28, "Marine_Dhalmel", 34, 37 },
    TargetLevels{ 28, "Raven", 36, 38 },
    TargetLevels{ 29, "Evil_Weapon", 37, 38 },
    TargetLevels{ 30, "Lesser_Gaylas", 41, 42 },
    TargetLevels{ 31, "Greater_Gayla", 43, 44 },
    TargetLevels{ 32, "Gazer", 41, 43 },
    TargetLevels{ 33, "Lesser_Gaylas", 39, 42 },
    TargetLevels{ 33, "Ogrefly", 41, 44 },
    TargetLevels{ 34, "Labyrinth_Lizard_CN", 49, 51 },
    TargetLevels{ 35, "Cockatrice", 50, 53 },
    TargetLevels{ 36, "Funnel_Bats_BO", 52, 55 },
    TargetLevels{ 37, "Dragonfly_CN", 55, 58 },
    TargetLevels{ 38, "Bark_Spider", 60, 63 },
    TargetLevels{ 39, "Variable_Hare", 58, 61 },
    TargetLevels{ 39, "Uleguerand_Tiger", 61, 63 },
    TargetLevels{ 40, "Killing_Weapon", 60, 64 },
    TargetLevels{ 40, "Ominous_Weapon", 61, 65 },
    TargetLevels{ 41, "Robber_Crab", 62, 66 },
    TargetLevels{ 42, "Monarch_Ogrefly", 65, 67 },
    TargetLevels{ 43, "Goblin_Alchemist", 65, 68 },
    TargetLevels{ 43, "Goblin_Mercenary", 65, 68 },
    TargetLevels{ 43, "Goblin_Shepherd", 65, 68 },
    TargetLevels{ 43, "Robber_Crab", 65, 68 },
    TargetLevels{ 44, "Robber_Crab", 64, 67 },
    TargetLevels{ 44, "Velociraptor", 66, 69 },
    TargetLevels{ 44, "Terror_Pugil", 66, 70 },
    TargetLevels{ 45, "Deinonychus", 65, 68 },
    TargetLevels{ 46, "Velociraptor", 66, 69 },
    TargetLevels{ 47, "Orcish_Bowshooter", 42, 46 },
    TargetLevels{ 47, "Orcish_Footsoldier", 43, 47 },
    TargetLevels{ 47, "Orcish_Gladiator", 44, 48 },
    TargetLevels{ 47, "Orcish_Trooper", 45, 49 },
    TargetLevels{ 48, "Orcish_Veteran", 52, 56 },
    TargetLevels{ 48, "Orcish_Predator", 53, 57 },
    TargetLevels{ 48, "Orcish_Zerker", 54, 58 },
    TargetLevels{ 48, "Orcish_Warchief", 55, 59 },
    TargetLevels{ 49, "Orcish_Farkiller", 62, 72 },
    TargetLevels{ 49, "Orcish_Dreadnought", 63, 72 },
    TargetLevels{ 49, "Orcish_Champion", 64, 72 },
    TargetLevels{ 49, "Orcish_Dragoon", 65, 72 },
    TargetLevels{ 49, "Orcish_Protector", 70, 72 },
    TargetLevels{ 50, "Nival_Raptor", 68, 70 },
    TargetLevels{ 51, "Tracker_Antlion", 70, 73 },
    TargetLevels{ 52, "Torama", 70, 73 },
    TargetLevels{ 53, "Antican_Aedilis", 62, 72 },
    TargetLevels{ 53, "Antican_Antesignanus", 62, 72 },
    TargetLevels{ 53, "Antican_Quaestor", 62, 72 },
    TargetLevels{ 53, "Antican_Triarius", 62, 72 },
    TargetLevels{ 54, "Tragopan", 71, 73 },
    TargetLevels{ 55, "Sand_Cockatrice", 71, 74 },
    TargetLevels{ 56, "Processionaire", 72, 75 },
    TargetLevels{ 57, "Tyrannotaur", 72, 75 },
    TargetLevels{ 57, "Fachan", 73, 75 },
    TargetLevels{ 57, "Dread_Demon_UR", 75, 77 },
    TargetLevels{ 57, "Gore_Demon_UR", 75, 77 },
    TargetLevels{ 57, "Judicator_Demon_UR", 75, 77 },
    TargetLevels{ 57, "Stygian_Demon_UR", 75, 77 },
    TargetLevels{ 58, "Steelshell", 73, 76 },
    TargetLevels{ 58, "Steelshell_2", 73, 76 },
    TargetLevels{ 59, "Elder_Goobbue", 74, 77 },
    TargetLevels{ 60, "Hobgoblin_Animalier", 72, 74 },
    TargetLevels{ 60, "Hobgoblin_Fascinator", 72, 74 },
    TargetLevels{ 60, "Hobgoblin_Martialist", 72, 74 },
    TargetLevels{ 60, "Hobgoblin_Venerer", 72, 74 },
    TargetLevels{ 61, "Catoblepas", 76, 77 },
    TargetLevels{ 62, "Darter", 75, 78 },
    TargetLevels{ 63, "Doom_Mage", 65, 67 },
    TargetLevels{ 63, "Doom_Soldier", 65, 67 },
    TargetLevels{ 64, "Doom_Guard", 75, 77 },
    TargetLevels{ 64, "Doom_Warlock", 76, 78 },
    TargetLevels{ 65, "Greater_Manticore", 76, 79 },
    TargetLevels{ 66, "Darter", 76, 79 },
    TargetLevels{ 66, "Bark_Tarantula", 77, 80 },
    TargetLevels{ 67, "Ovinnik", 77, 79 },
    TargetLevels{ 67, "Greater_Cockatrice", 78, 80 },
    TargetLevels{ 68, "Apocalyptic_Weapon", 78, 80 },
    TargetLevels{ 68, "Infernal_Weapon", 79, 81 },
    TargetLevels{ 69, "King_Buffalo", 79, 82 },
    TargetLevels{ 70, "Molech", 79, 82 },
    TargetLevels{ 70, "Smolenkos", 80, 82 },
    TargetLevels{ 70, "Kindred_Black_Mage_UR", 81, 84 },
    TargetLevels{ 70, "Kindred_Dark_Knight_UR", 81, 84 },
    TargetLevels{ 70, "Kindred_Summoner_UR", 81, 84 },
    TargetLevels{ 70, "Kindred_Warrior_UR", 81, 84 },
    TargetLevels{ 71, "Acrophies", 33, 34 },
    TargetLevels{ 72, "Bogy_LDT", 30, 32 },
    TargetLevels{ 73, "Goblin_Gambler", 27, 30 },
    TargetLevels{ 73, "Goblin_Leecher", 27, 30 },
    TargetLevels{ 73, "Goblin_Mugger", 27, 30 },
    TargetLevels{ 73, "Giant_Gatekeeper", 28, 30 },
    TargetLevels{ 73, "Giant_Guard", 28, 30 },
    TargetLevels{ 73, "Giant_Lobber", 28, 30 },
    TargetLevels{ 73, "Giant_Sentry", 28, 30 },
} };

// kCamps then kWikiCamps. A kCamps index keeps its meaning; a wiki row's index is kCamps.size() + its kWikiCamps index.
// Table pins, stays and built spots carry indices into this list.
inline constexpr auto kAllCamps = []()
{
    std::array<Camp, kCamps.size() + kWikiCamps.size()> out{};
    std::size_t at = 0;
    for (const auto& row : kCamps)
    {
        out[at++] = row;
    }
    for (const auto& row : kWikiCamps)
    {
        out[at++] = row;
    }
    return out;
}();

inline constexpr auto wikiIndex(const std::size_t index) -> bool
{
    return index >= kCamps.size() && index < kAllCamps.size();
}

// A kWikiCamps row covers this party level.
inline constexpr auto wikiCovers(const int level) -> bool
{
    for (const auto& row : kWikiCamps)
    {
        if (level >= static_cast<int>(row.lo) && level <= static_cast<int>(row.hi))
        {
            return true;
        }
    }
    return false;
}

// A zone with any kWikiCamps row. With the switch on, the wiki rows replace that zone's kCamps rows (review round: the
// old Buburimu 12-19 grab bag never comes back as a fallback).
inline constexpr auto wikiZone(const uint16_t zone) -> bool
{
    for (const auto& row : kWikiCamps)
    {
        if (row.zone == zone)
        {
            return true;
        }
    }
    return false;
}

// Which rows a party table pick may use. Off: kCamps only (the switch off, or a level outside 10-75), as before.
// Wiki: the kWikiCamps rows, plus the kCamps 76+ rows (they stay; campRowSeen hides them at LEVEL_CAP 75).
// Fallback (the wiki pass gave no camp): the kCamps rows of zones with no kWikiCamps row, plus the 76+ rows.
enum class RowPass : uint8_t
{
    Off,
    Wiki,
    Fallback,
};

inline constexpr auto tableRowInPass(const std::size_t index, const RowPass pass) -> bool
{
    if (index >= kAllCamps.size())
    {
        return false;
    }
    const auto& row  = kAllCamps[index];
    const bool  wiki = wikiIndex(index);
    switch (pass)
    {
        case RowPass::Off: return !wiki;
        case RowPass::Wiki: return wiki || levelcapRow(row);
        case RowPass::Fallback: return !wiki && (levelcapRow(row) || !wikiZone(row.zone));
    }
    return false;
}

// The pick runs the switch's passes for this level: outside 10-75 (or the switch off) Off alone.
inline constexpr auto wikiLevel(const int level) -> bool
{
    return level >= kWikiLevelLo && level <= kWikiLevelHi;
}

} // namespace bots::camps
