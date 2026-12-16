// Camp rows. No server types, so the camp-list test can compile with -I. only.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace bots::camps
{

struct Camp
{
    uint16_t zone;
    uint8_t  lo;
    uint8_t  hi;
    std::string_view targets; // comma separated template names
};

// A 76-99 band. The classic rows all start at 70 or below.
inline constexpr auto levelcapRow(const Camp& row) -> bool
{
    return row.lo >= 76;
}

// CAMPS_GUSGEN_OUTPOST. Gusgen below the 80-86 band, and the Valkurm band that starts at 18.
// The beach row (10-18) and the Gusgen levelcap row stay in the list either way.
inline constexpr auto optionalRow(const Camp& row) -> bool
{
    if (row.zone == 196 && row.lo < 76)
    {
        return true;
    }
    if (row.zone == 103 && row.lo >= 18)
    {
        return true;
    }
    return false;
}

// The row is a camp for this level. optionalOn is CAMPS_GUSGEN_OUTPOST. Switch off hides those rows.
inline constexpr auto campCovers(const Camp& row, const int level, const bool optionalOn) -> bool
{
    if (optionalRow(row) && !optionalOn)
    {
        return false;
    }
    return level >= static_cast<int>(row.lo) && level <= static_cast<int>(row.hi);
}

inline constexpr std::array<Camp, 68> kCamps{ {
    Camp{ 102, 6, 15, "Acro_Bat,Akbaba_LTP,Gale_Bats,Ghost,Goblin_Ambusher,Goblin_Butcher,Goblin_Digger_far,Goblin_Fisher,Goblin_Thug,Goblin_Tinkerer,Goblin_Weaver,Grass_Funguar,Grenade,Huge_Wasp,Mad_Sheep,Orcish_Fodder,Orcish_Grappler,Orcish_Grunt,Orcish_Mesmerizer,Orcish_Neckchopper,Orcish_Stonechucker,Plague_Bats,Poison_Bat,Poison_Funguar_LTP,Poltergeist,Rock_Eater,Skeleton_Sorcerer,Skeleton_Warrior,Steppe_Hare,Strolling_Sapling_LTP_KH,Thickshell,Wolf_Zombie" }, // La_Theine_Plateau (solo)
    Camp{ 108, 6, 15, "Amber_Quadav,Amethyst_Quadav,Ghost,Goblin_Ambusher,Goblin_Butcher,Goblin_Digger_far,Goblin_Thug,Goblin_Tinkerer,Goblin_Weaver,Greater_Quadav,Grenade,Huge_Wasp,Mad_Sheep,Mist_Lizard,Onyx_Quadav,Poltergeist,Rock_Eater,Skeleton_Sorcerer,Skeleton_Warrior,Strolling_Sapling_LTP_KH,Veteran_Quadav,Wolf_Zombie,Young_Quadav" }, // Konschtat_Highlands (solo)
    Camp{ 117, 6, 15, "Akbaba_TC,Barghest,Canyon_Crawler,Canyon_Rarab,Ghost,Goblin_Ambusher,Goblin_Butcher,Goblin_Digger_far,Goblin_Thug,Goblin_Tinkerer,Goblin_Weaver,Grenade,Killer_Bee,Poltergeist,Pygmaioi,Skeleton_Sorcerer,Skeleton_Warrior,Strolling_Sapling,Wild_Dhalmel,Yagudo_Acolyte,Yagudo_Initiate,Yagudo_Mendicant,Yagudo_Persecutor,Yagudo_Piper,Yagudo_Scribe" }, // Tahrongi_Canyon (solo)
    Camp{ 118, 12, 19, "Bogy,Bull_Dhalmel,Carnivorous_Crawler,Ghoul_blm,Goblin_Ambusher,Goblin_Bounty_Hunter,Goblin_Butcher,Goblin_Digger_far,Goblin_Gambler,Goblin_Leecher,Goblin_Mugger,Goblin_Tinkerer,Mighty_Rarab,Poison_Leech,Shoal_Pugil_3608,Snipper,Sylvestre,Will-o-the-Wisp,Zombie_war,Zu" }, // Buburimu_Peninsula (classic)
    // S415 R35: lizards first, then crabs and pugils on the shore (the owner, who plays FFXI). Server spawns: Hill_Lizard 15-19,
    // Snipper 18-22, Beach_Pugil 23-26. The old list's flock bats (12-15, they link), Sand_Hare (15-18) and the goblins /
    // ghouls / flies are not where parties camp; the puller may still take them as they wander by (pickTarget's second pass).
    Camp{ 103, 10, 18, "Beach_Pugil,Hill_Lizard,Snipper" }, // Valkurm_Dunes (classic)
    Camp{ 104, 18, 25, "Boggart,Bogy,Brutal_Sheep,Forest_Leech,Forest_Tiger,Ghoul_war,Goblin_Ambusher,Goblin_Butcher,Goblin_Digger_far,Goblin_Gambler,Goblin_Leecher,Goblin_Mugger,Goblin_Tinkerer,Jugner_Funguar,Land_Pugil,Orcish_Cursemaker,Orcish_Fighter,Orcish_Grunt,Orcish_Neckchopper,Orcish_Serjeant,Orcish_Stonechucker,Scavenging_Hound,Screamer,Snipper,Stag_Beetle,Walking_Tree,Wandering_Sapling,Will-o-the-Wisp,Zombie_blm" }, // Jugner_Forest (classic)
    Camp{ 109, 18, 25, "Black_Bat,Bog_Bunny,Bog_Dog,Bogy,Brass_Quadav,Carnivorous_Crawler,Copper_Quadav,Fox_Fire,Gadfly,Ghoul_war,Goblin_Ambusher,Goblin_Butcher,Goblin_Digger_far,Goblin_Gambler,Goblin_Leecher,Goblin_Mugger,Goblin_Tinkerer,Goobbue,Greater_Quadav,Land_Pugil,Malboro,Marsh_Funguar,Night_Bats_MM_PM,Old_Quadav,Onyx_Quadav,Snipper,Thread_Leech,Veteran_Quadav,Water_Wasp,Zombie_blm" }, // Pashhow_Marshlands (classic)
    Camp{ 119, 18, 25, "Axe_Beak,Black_Bat,Boggart,Bogy,Coeurl,Crane_Fly,Goblin_Ambusher,Goblin_Butcher,Goblin_Digger_far,Goblin_Gambler,Goblin_Leecher,Goblin_Mugger,Goblin_Tinkerer,Hill_Lizard,Jubjub,Night_Bats_MM_PM,Raptor,Scavenging_Hound,Stag_Beetle,Wandering_Sapling,Will-o-the-Wisp,Yagudo_Mendicant,Yagudo_Persecutor,Yagudo_Piper,Yagudo_Priest,Yagudo_Theologist,Yagudo_Votary,Zombie_blm,Zombie_war" }, // Meriphataud_Mountains (classic)
    Camp{ 126, 18, 25, "Acrophies,Ancient_Bat_Qufim,Banshee,Clipper,Dancing_Weapon,Dark_Bats,Giant_Ascetic,Giant_Hunter,Giant_Ranger,Giant_Trapper,Glow_Bat,Greater_Pugil_QI,Land_Worm_Qufim,Seeker_Bats_KT_RP_Qufim,Wight_blm,Wight_war" }, // Qufim_Island (classic)
    Camp{ 173, 20, 27, "Bogy,Clipper,Combat_KT,Greater_Pugil_KT_GM,Huge_Spider,Jelly_KT_GM,Land_Worm_Korroloka,Sea_Monk,Seeker_Bats_KT_RP_Qufim,Thread_Leech" }, // Korroloka_Tunnel (classic)
    Camp{ 123, 24, 33, "Creek_Sahagin,Death_Jacket_jungle,Goblin_Digger_jungle,Goblin_Furrier,Goblin_Smithy,Ivory_Lizard,Jungle_Coeurl,Makara,River_Sahagin,Soldier_Crawler,Stream_Sahagin,Young_Opo-opo,Yuhtunga_Mandragora" }, // Yuhtunga_Jungle (classic)
    Camp{ 124, 27, 36, "Big_Jaw,Goblin_Digger_jungle,Goblin_Pathfinder,Goblin_Reaper,Goblin_Shaman,Goblin_Smithy,White_Lizard,Worker_Crawler,Yhoator_Mandragora,Yhoator_Wasp,Young_Opo-opo" }, // Yhoator_Jungle (classic)
    Camp{ 4, 28, 37, "Alraune,Coastal_Opo-opo,Coralline_Uragnite,Eft,Goblin_Pathfinder,Goblin_Shaman,Ignis_Fatuus_Bibiki_Bay,Island_Rarab,Jagil,Kraken,Marine_Dhalmel,Raven,Toucan,Viscous_Clot" }, // Bibiki_Bay (bgwiki)
    Camp{ 197, 32, 44, "Caveberry,Death_Jacket_CN_RFS,Doom_Scorpion,Killer_Mushroom,Labyrinth_Lizard_CN,Maze_Lizard,Nest_Beetle,Puroboros,Soldier_Crawler,Soul_Stinger,Worker_Crawler_CN" }, // Crawlers_Nest (bgwiki)
    Camp{ 114, 30, 39, "Antican_Auxiliarius,Antican_Decurio,Antican_Faber,Antican_Funditor,Antican_Sagittarius,Antican_Speculator,Desert_Dhalmel,Doom_Scorpion,Flesh_Eater_EAD,Giant_Spider,Lost_Soul_blm,Lost_Soul_war,Sabotender,Sand_Beetle" }, // Eastern_Altepa_Desert (bgwiki)
    Camp{ 200, 32, 44, "Bhuta,Borer_Beetle,Citadel_Bats,Clockwork_Pod_GC,Demonic_Weapon,Fallen_Evacuee_blm,Fallen_Evacuee_war,Fallen_Soldier_blm,Fallen_Soldier_war,Oil_Spill,Puroboros_EN_GC,Revenant_NGS_EN_GC,Siege_Bat,Wingrats_GC" }, // Garlaige_Citadel (bgwiki)
    Camp{ 7, 31, 40, "Attohwa_Coeurl,Burrow_Antlion,Chasm_Lizard,Doom_Scorpion,Flesh_Eater_AC,Gallinipper_AC,Goblin_Furrier,Goblin_Pathfinder,Goblin_Poacher,Goblin_Reaper,Goblin_Robber,Goblin_Shaman,Goblin_Smithy,Goblin_Trader,Hecteyes_AC,Hunter_Antlion,Ogrefly,Tracer_Antlion,Will-o-the-Wykes" }, // Attohwa_Chasm (bgwiki)
    Camp{ 121, 35, 44, "Goblin_Poacher,Goblin_Reaper,Goblin_Robber_SoZ,Goblin_Trader,Goobbue_Gardener,Goobbue_Parasite,Hell_Hound,Lesser_Gaylas,Master_Coeurl,Myxomycete,Ogrefly,Puroboros,Revenant_SoZ_ENS_FY,Rock_Golem,Rot_Prowler" }, // The_Sanctuary_of_ZiTah (bgwiki)
    Camp{ 176, 37, 46, "Bigclaw_aggro,Brook_Sahagin,Ghast_blm,Ghast_war,Grotto_Pugil,Ironshell,Lake_Sahagin,Ooze,Pond_Sahagin,Riparian_Sahagin,Rivulet_Sahagin,Royal_Leech,Sahagin_Parasite,Sea_Bonze,Spring_Sahagin,Undead_Bats_SSG,Vampire_Bat" }, // Sea_Serpent_Grotto (classic)
    Camp{ 213, 40, 50, "Cockatrice,Flying_Manta,Goblin_Bouncer,Goblin_Enchanter,Goblin_Hunter,Goblin_Miner,Goblin_Poacher,Goblin_Reaper,Goblin_Robber,Goblin_Trader,Labyrinth_Leech,Mushussu_LO" }, // Labyrinth_of_Onzozo (bgwiki)
    Camp{ 195, 40, 50, "Azer,Blood_Soul,Fallen_Knight_EN,Gazer,Hell_Hound,Ka_blm,Ka_rng,Ka_thf,Ka_war,Lich,Lost_Soul_blm_EN,Lost_Soul_war_EN,Marchosias,Mummy,Puroboros_EN_GC,Revenant_NGS_EN_GC,Shade_drk,Shade_rng,Shade_thf,Shade_war,Tomb_Wolf,Utukku_EN_FY" }, // The_Eldieme_Necropolis (bgwiki)
    Camp{ 125, 40, 49, "Antican_Eques,Antican_Essedarius,Antican_Hoplomachus,Antican_Lanista,Antican_Retiarius,Antican_Secutor,Cactuar,Desert_Beetle,Desert_Dhalmel,Desert_Manticore,Desert_Spider,Desert_Worm,Fallen_Knight,Goblin_Bouncer,Goblin_Digger_far,Goblin_Enchanter,Goblin_Hunter,Goblin_Welldigger,Lich,Tulwar_Scorpion" }, // Western_Altepa_Desert (classic)
    Camp{ 174, 52, 62, "Cave_Worm_KT,Deinonychus,Diplopod,Goblin_Alchemist,Goblin_Bandit,Goblin_Mercenary,Goblin_Tamer,Haunt,Kuftal_Digger,Recluse_Spider,Robber_Crab,Sabotender_Sediendo,Sand_Lizard" }, // Kuftal_Tunnel (classic)
    Camp{ 205, 55, 66, "Dire_Bat,Dodomeki,Eotyrannus,Goblin_Alchemist,Goblin_Bandit,Goblin_Mercenary,Goblin_Shepherd,Nightmare_Bats_Ifrits_Cauldron,Old_Opo-opo,Sulfur_Scorpion,Volcanic_Bomb,Volcanic_Gas,Volcano_Wasp" }, // Ifrits_Cauldron (classic)
    Camp{ 212, 40, 48, "Goblin_Poacher,Goblin_Reaper,Goblin_Robber,Greater_Gaylas,Hawker,Hell_Bat,Labyrinth_Leech,Labyrinth_Lizard_GT,Makara" }, // Gustav_Tunnel (classic)
    Camp{ 153, 50, 60, "Bark_Spider,Death_Cap,Knight_Crawler_BT,Morbol_Menace,Moss_Eater,Mourioche,Old_Goobbue,Robber_Crab" }, // The_Boyahda_Tree (classic)
    Camp{ 167, 51, 60, "Bloodsucker_BO,Dark_Aspic,Funnel_Bats_BO,Garm_BO,Haunt,Hecatomb_Hound,Mousse_BO,Werebat" }, // Bostaunieux_Oubliette (bgwiki)
    Camp{ 113, 55, 65, "Beach_Bunny,Doom_Mage,Doom_Soldier,Enna-enna,Fantasma,Goblin_Alchemist,Goblin_Bandit,Goblin_Mercenary,Goblin_Shepherd,Robber_Crab,Sand_Cockatrice,Sand_Lizard_CT,Terror_Pugil,Velociraptor" }, // Cape_Teriggan (classic)
    Camp{ 208, 56, 65, "Antican_Aedilis,Antican_Antesignanus,Antican_Hastatus,Antican_Praefectus,Antican_Princeps,Antican_Quaestor,Antican_Signifer,Antican_Triarius,Girtab,Helm_Beetle,Sabotender_Bailaor,Sand_Digger,Sand_Eater,Sand_Lizard,Sand_Tarantula,Spelunking_Sabotender" }, // Quicksand_Caves (classic)
    Camp{ 5, 60, 70, "Akselloak,Brontotaur,Buffalo,Cwn_Annwn,Doom_Mage,Doom_Soldier,Dread_Demon_UR,Fachan,Giant_Buffalo,Glacier_Eater,Gore_Demon_UR,Judicator_Demon_UR,Mindgazer,Morozko,Mountain_Worm,Nightmare_Bats_Uleguerand_Range,Nival_Raptor,Phasma,Polar_Hare,Snoll,Srei_Ap,Stygian_Demon_UR,Succubus_Bats_Uleguerand_Range,Tyrannotaur,Uleguerand_Tiger" }, // Uleguerand_Range (classic)
    Camp{ 51, 55, 65, "Aht_Urhgan_Attercop,Ameretat,Carmine_Eruca,Defoliate_Treant,Fomor_Bard_WW_BT,Fomor_Beastmaster_WW_BT,Fomor_Paladin_WW_BT,Fomor_Thief,Haunt,Lesser_Colibri,Mamool_Ja_Bounder,Mamool_Ja_Mimicker,Mamool_Ja_Savant,Mamool_Ja_Sophist,Mamool_Ja_Zenist,Puk_WW,Red_Kisser,Soldier_Pephredo,Treant_Sapling_WW_BT,Wajaom_Tiger,Woodland_Runner,Woodtroll_Dark_Knight,Woodtroll_Monk,Woodtroll_Ranger,Woodtroll_Warrior,Worker_Pephredo" }, // Wajaom_Woodlands (bgwiki)
    Camp{ 52, 61, 70, "Aht_Urhgan_Attercop,Ameretat,Colibri,Colorful_Treant,Date_Eruca,Fomor_Bard_WW_BT,Fomor_Beastmaster_WW_BT,Fomor_Paladin_WW_BT,Fomor_Thief,Haunt,Incubus_Bats_BT,Lesser_Colibri,Olden_Treant,Red_Kisser,Treant_Sapling_WW_BT,Troll_Sabreur,Troll_Shieldbearer,Troll_Surveillant,Wajaom_Tiger" }, // Bhaflau_Thickets (bgwiki)
    Camp{ 79, 55, 67, "Caedarva_Leech,Chigoe_Small,Guard_Skeleton_blm,Guard_Skeleton_war,Jnun_CM,Marsh_Murre,Mature_Treant,Oil_Slick_CM,Orderly_Imp,Puktrap,Qiqirn_Mireguide,Qiqirn_Rock_Hound,Treant_Sapling_AS_CM,Wild_Karakul" }, // Caedarva_Mire (bgwiki)
    Camp{ 61, 65, 75, "Assassin_Fly,Assassin_Fly_Large,Ebony_Pudding,Hilltroll_Dark_Knight,Hilltroll_Monk,Hilltroll_Paladin,Hilltroll_Puppetmaster,Hilltroll_Red_Mage,Hilltroll_Warrior,King_Apkallu,Magmatic_Eruca,Mountain_Clot,Phasma,Sicklemoon_Jagil,Sweeping_Cluster,Volcanic_Leech,Wamoura,Wamoura_Prince,Wootzshell,Zhayolm_Apkallu" }, // Mount_Zhayolm (classic)
    Camp{ 68, 65, 75, "Aydeewa_Diremite,Cave_Tiger,Defoliator,Fossorial_Flea,Great_Ameretat,Mold_Eater,Mycohopper,Phlebotomic_Slug,Puktrap,Qiqirn_Archaeologist,Qiqirn_Enterpriser,Qiqirn_Lieuter,Qiqirn_Mosstrooper,Slime_Mold,Treant_Sapling_AS_CM" }, // Aydeewa_Subterrane (classic)
    Camp{ 62, 65, 75, "Antares_H,Black_Pudding,Dahak,Ebony_Pudding,Friars_Lantern,Friars_Lantern_Grow,Magmatic_Eruca,Moblin_Billionaire,Moblin_Millionaire,Purgatory_Bat_Halvung,Qiqirn_Diamantaire,Qiqirn_Mercenary,Troll_Artilleryman_H,Troll_Cameist,Troll_Combatant,Troll_Cuirasser_H,Troll_Engraver,Troll_Gemologist,Troll_Grenadier_H,Troll_Ironworker,Troll_Lapidarist,Troll_Machinist,Troll_Scrimer,Troll_Smelter,Troll_Stoneworker,Troll_Targeteer,Volcanic_Bats,Wamoura,Wamouracampa,Wamouracampa_Small" }, // Halvung (classic)
    Camp{ 24, 70, 75, "Abraxas,Fomor_Bard_LM,Fomor_Black_Mage_LM,Fomor_Dark_Knight_LM,Fomor_Dragoon_LM,Fomor_Paladin_LM,Fomor_Red_Mage_LM,Tavnazian_Ram" }, // Lufaise_Meadows (classic)
    Camp{ 5, 76, 83, "Agloolik,Kindred_Black_Mage_UR,Kindred_Dark_Knight_UR,Kindred_Summoner_UR,Kindred_Warrior_UR,King_Buffalo,Molech,Scowlenkos,Smolenkos" }, // Uleguerand_Range (levelcap)
    Camp{ 62, 76, 82, "Antares_H,Ebony_Pudding,Friars_Lantern,Friars_Lantern_Grow,Moblin_Billionaire,Moblin_Millionaire,Troll_Artilleryman_H,Troll_Combatant,Troll_Cuirasser_H,Troll_Grenadier_H,Troll_Machinist,Troll_Scrimer,Troll_Targeteer,Wamoura" }, // Halvung (levelcap)
    Camp{ 61, 76, 88, "Dahak,Ebony_Pudding,Hilltroll_Dark_Knight,Hilltroll_Monk,Hilltroll_Paladin,Hilltroll_Puppetmaster,Hilltroll_Ranger,Hilltroll_Red_Mage,Hilltroll_Warrior,King_Apkallu,Orichalcumshell,Scoriaceous_Eruca,Sulphuric_Jagil,Sweeping_Cluster,Wamoura_Prince" }, // Mount_Zhayolm (levelcap)
    Camp{ 24, 76, 80, "Abraxas,Fomor_Dark_Knight_LM,Fomor_Red_Mage_LM" }, // Lufaise_Meadows (levelcap)
    Camp{ 160, 76, 79, "Bullbeggar,Den_Scorpion,Doom_Toad,Puck,Tormentor" }, // Den_of_Rancor (levelcap)
    Camp{ 54, 76, 88, "Bhoot,Draugar_Servant_blm,Draugar_Servant_drg,Draugar_Servant_drk,Draugar_Servant_thf,Dweomershell,Emperor_Apkallu,Jnun_AR,Lahama,Lamia_Idolater_blm,Lamia_Idolater_drk,Merrow_Songstress,Merrow_Typhoondancer_Large,Merrow_Wavedancer,Naraka_Bat,Nirgali,Nostokulshedra,Seneschal_Imp_AR,Soulflayer" }, // Arrapago_Reef (levelcap)
    Camp{ 79, 76, 88, "Draugar_Servant_drg,Draugar_Servant_drk,Draugar_Servant_thf,Elder_Treant,Ephramadian_Shade_cor,Ephramadian_Shade_mnk,Ephramadian_Shade_rdm,Ephramadian_Shade_rng,Heraldic_Imp_CM,Jnun_CM,Lamia_Idolater_blm,Lamia_Idolater_drk,Mosshorn,Slough_Skua,Soulflayer,Spongilla_Fly,Vauxia_Fly" }, // Caedarva_Mire (levelcap)
    Camp{ 68, 82, 88, "Deforester,Mycoskulker,Slime_Eater" }, // Aydeewa_Subterrane (levelcap)
    Camp{ 191, 81, 91, "Couloir_Leech,Fume_Lizard,Goblin_Bladesmith,Goblin_Brigand,Goblin_Bushwhacker,Goblin_Conjurer,Goblin_Headsman,Goblin_Healer,Natty_Gibbon,Prim_Pika,Trimmer,Witchetty_Grub" }, // Dangruf_Wadi (levelcap)
    Camp{ 166, 83, 89, "Bilesucker,Goblin_Artificer,Goblin_Chaser,Goblin_Hoodoo,Goblin_Tanner,Hovering_Oculus" }, // Ranguemont_Pass (levelcap)
    Camp{ 196, 80, 86, "Accursed_Soldier,Accursed_Sorcerer,Madfly,Rockmill" }, // Gusgen_Mines (levelcap)
    Camp{ 193, 79, 87, "Bilis_Leech,Buds_Bunny,Swagger_Spruce,Targe_Beetle" }, // Ordelles_Caves (levelcap)
    Camp{ 198, 79, 87, "Bleeder_Leech,Chaser_Bats,Crypterpillar,Warren_Bat" }, // Maze_of_Shakhrami (levelcap)
    Camp{ 195, 86, 92, "Hellbound_Warlock,Hellbound_Warrior,Nekros_Hound" }, // The_Eldieme_Necropolis (levelcap)
    Camp{ 197, 87, 94, "Dancing_Jewel,King_Crawler,Olid_Funguar,Vespo" }, // Crawlers_Nest (levelcap)
    Camp{ 200, 87, 95, "Donjon_Bat,Fortalice_Bats,Kaboom,Warden_Beetle" }, // Garlaige_Citadel (levelcap)
    Camp{ 167, 90, 96, "Blind_Bat,Dabilla,Nachtmahr,Panna_Cotta,Wurdalak" }, // Bostaunieux_Oubliette (levelcap)
    Camp{ 169, 90, 97, "Blackwater_Pugil,Deviling_Bats,Drowned_Bones,Flume_Toad,Plunderer_Crab,Poroggo_Excavator,Sodden_Bones,Starborer" }, // Toraimarai_Canal (levelcap)
    Camp{ 204, 92, 98, "Balayang,Sentient_Carafe,Wekufe" }, // FeiYin (levelcap)
    Camp{ 213, 91, 96, "Babaulas,Boribaba" }, // Labyrinth_of_Onzozo (levelcap)
    Camp{ 173, 84, 88, "Lacerator,Spool_Leech" }, // Korroloka_Tunnel (levelcap)
    Camp{ 153, 97, 99, "Mourning_Crawler,Snaggletooth_Peapuk,Viseclaw" }, // The_Boyahda_Tree (levelcap)
    Camp{ 12, 76, 78, "Goblin_Hangman,Goblin_Headman,Goblin_Junkman,Goblin_Marksman,Goblin_Swordsman,Moblin_Aidman,Moblin_Engineman,Moblin_Roadman,Moblin_Scalpelman,Moblin_Topsman" }, // Newton_Movalpolos (levelcap)
    Camp{ 122, 76, 80, "Apocalyptic_Weapon,Darksteel_Golem,Infernal_Weapon" }, // RoMaeve (levelcap)
    Camp{ 212, 76, 78, "Antares_GT,Doom_Guard,Doom_Warlock,Erlik,Typhoon_Wyvern" }, // Gustav_Tunnel (levelcap)
    Camp{ 212, 97, 99, "Boulder_Eater,Pygmytoise" }, // Gustav_Tunnel (levelcap)
    Camp{ 174, 76, 79, "Greater_Cockatrice,Ladon,Ovinnik" }, // Kuftal_Tunnel (levelcap)
    Camp{ 174, 96, 99, "Kuftal_Delver,Machairodus" }, // Kuftal_Tunnel (levelcap)
    // CAMPS_GUSGEN_OUTPOST. Low floors from this server's spawns: skeletons 15-17, mushrooms 20-23,
    // then ghouls, bandersnatches, ore eaters, wendigos, bogies and amphisbaena through 30. No bats.
    Camp{ 196, 15, 22, "Skeleton_Warrior_GM,Fly_Agaric_GM" }, // Gusgen_Mines (low)
    Camp{ 196, 20, 30, "Ghoul_war_GM_MoS,Ghoul_blm_GM,Bandersnatch,Ore_Eater,Wendigo_war,Bogy,Amphisbaena" }, // Gusgen_Mines (low)
    // Field mobs within a few hundred yalms of the outpost, through 26. The goblins on the outpost itself are 30-35 and are not in this row.
    Camp{ 103, 18, 26, "Damselfly,Brutal_Sheep,Ghoul_war,Ghoul_blm,Thread_Leech,Goblin_Mugger,Goblin_Leecher,Goblin_Gambler,Will-o-the-Wisp" }, // Valkurm_Dunes (outpost)
} };

} // namespace bots::camps
