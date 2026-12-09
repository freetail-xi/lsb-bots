#pragma once

// S415 R46 test data (tests/valkurm_ghelsba_test.cc). Not part of the xi_map build.
// Generated from server-ref data/zones/*/zone.yaml zonelines (from = origin, at = landing) by the R46 notes' script:
// every zone on some Valkurm Dunes -> Fort Ghelsba road priced under ~34 min straight (5.9 yalms/s + 10 s a line).
const std::vector<std::string> kZoneNames = {
    "bastok_markets", // 0
    "bastok_mines", // 1
    "batallia_downs", // 2
    "beadeaux", // 3
    "bearclaw_pinnacle", // 4
    "beaucedine_glacier", // 5
    "behemoths_dominion", // 6
    "bostaunieux_oubliette", // 7
    "cape_teriggan", // 8
    "carpenters_landing", // 9
    "castle_zvahl_baileys", // 10
    "castle_zvahl_keep", // 11
    "chateau_doraguille", // 12
    "cloister_of_frost", // 13
    "cloister_of_gales", // 14
    "crawlers_nest", // 15
    "dangruf_wadi", // 16
    "davoi", // 17
    "east_ronfaure", // 18
    "feiyin", // 19
    "fort_ghelsba", // 20
    "garlaige_citadel", // 21
    "ghelsba_outpost", // 22
    "gusgen_mines", // 23
    "gustav_tunnel", // 24
    "horlais_peak", // 25
    "jugner_forest", // 26
    "king_ranperres_tomb", // 27
    "konschtat_highlands", // 28
    "korroloka_tunnel", // 29
    "kuftal_tunnel", // 30
    "la_theine_plateau", // 31
    "lower_delkfutts_tower", // 32
    "lower_jeuno", // 33
    "meriphataud_mountains", // 34
    "metalworks", // 35
    "mine_shaft_2716", // 36
    "monastic_cavern", // 37
    "newton_movalpolos", // 38
    "north_gustaberg", // 39
    "northern_san_doria", // 40
    "oldton_movalpolos", // 41
    "ordelles_caves", // 42
    "palborough_mines", // 43
    "pashhow_marshlands", // 44
    "port_bastok", // 45
    "port_jeuno", // 46
    "port_san_doria", // 47
    "psoxja", // 48
    "qubia_arena", // 49
    "qufim_island", // 50
    "quicksand_caves", // 51
    "qulun_dome", // 52
    "ranguemont_pass", // 53
    "rolanberry_fields", // 54
    "rulude_gardens", // 55
    "sauromugue_champaign", // 56
    "selbina", // 57
    "south_gustaberg", // 58
    "southern_san_doria", // 59
    "the_eldieme_necropolis", // 60
    "the_shrouded_maw", // 61
    "uleguerand_range", // 62
    "upper_jeuno", // 63
    "valkurm_dunes", // 64
    "valley_of_sorrows", // 65
    "waughroon_shrine", // 66
    "west_ronfaure", // 67
    "western_altepa_desert", // 68
    "xarcabard", // 69
    "yughott_grotto", // 70
    "zeruhn_mines", // 71
};
const std::vector<bool> kDungeon = {
    false, // bastok_markets
    false, // bastok_mines
    false, // batallia_downs
    true, // beadeaux
    false, // bearclaw_pinnacle
    false, // beaucedine_glacier
    false, // behemoths_dominion
    true, // bostaunieux_oubliette
    false, // cape_teriggan
    false, // carpenters_landing
    true, // castle_zvahl_baileys
    true, // castle_zvahl_keep
    false, // chateau_doraguille
    false, // cloister_of_frost
    false, // cloister_of_gales
    true, // crawlers_nest
    true, // dangruf_wadi
    true, // davoi
    false, // east_ronfaure
    true, // feiyin
    true, // fort_ghelsba
    true, // garlaige_citadel
    true, // ghelsba_outpost
    true, // gusgen_mines
    true, // gustav_tunnel
    false, // horlais_peak
    false, // jugner_forest
    true, // king_ranperres_tomb
    false, // konschtat_highlands
    true, // korroloka_tunnel
    true, // kuftal_tunnel
    false, // la_theine_plateau
    true, // lower_delkfutts_tower
    false, // lower_jeuno
    false, // meriphataud_mountains
    false, // metalworks
    false, // mine_shaft_2716
    true, // monastic_cavern
    true, // newton_movalpolos
    false, // north_gustaberg
    false, // northern_san_doria
    true, // oldton_movalpolos
    true, // ordelles_caves
    true, // palborough_mines
    false, // pashhow_marshlands
    false, // port_bastok
    false, // port_jeuno
    false, // port_san_doria
    true, // psoxja
    false, // qubia_arena
    false, // qufim_island
    true, // quicksand_caves
    true, // qulun_dome
    true, // ranguemont_pass
    false, // rolanberry_fields
    false, // rulude_gardens
    false, // sauromugue_champaign
    false, // selbina
    false, // south_gustaberg
    false, // southern_san_doria
    true, // the_eldieme_necropolis
    false, // the_shrouded_maw
    false, // uleguerand_range
    false, // upper_jeuno
    false, // valkurm_dunes
    false, // valley_of_sorrows
    false, // waughroon_shrine
    false, // west_ronfaure
    false, // western_altepa_desert
    false, // xarcabard
    true, // yughott_grotto
    true, // zeruhn_mines
};
const std::vector<Line> kLines = {
    { 0, "z6j0", 1, { -202.243f, 0.332f, -197.784f }, { -104.018f, 9.359f, 81.411f } }, // bastok_markets -> bastok_mines
    { 0, "z6j2", 45, { -233.956f, -1.943f, 92.340f }, { -194.012f, -0.138f, -76.239f } }, // bastok_markets -> port_bastok
    { 0, "z6j4", 58, { -365.697f, -13.544f, -185.638f }, { 259.963f, -1.928f, -183.317f } }, // bastok_markets -> south_gustaberg
    { 0, "z6j6", 35, { -211.990f, -13.216f, -0.046f }, { -9.168f, -1.595f, 0.001f } }, // bastok_markets -> metalworks
    { 0, "zmra", 0, { -146.160f, -6.766f, 29.920f }, { -177.000f, -9.400f, 30.026f } }, // bastok_markets -> bastok_markets
    { 0, "zmrc", 0, { -146.168f, -6.781f, -30.329f }, { -177.000f, -9.400f, -30.251f } }, // bastok_markets -> bastok_markets
    { 1, "z6i0", 58, { -15.961f, -5.475f, -136.018f }, { 579.993f, -1.928f, -305.077f } }, // bastok_mines -> south_gustaberg
    { 1, "z6i2", 0, { -104.080f, 8.101f, 84.578f }, { -201.904f, 1.928f, -194.828f } }, // bastok_mines -> bastok_markets
    { 1, "z6i4", 71, { -196.032f, -10.599f, -21.883f }, { 20.510f, -1.583f, 4.019f } }, // bastok_mines -> zeruhn_mines
    { 1, "zmrg", 1, { 121.831f, -3.367f, -71.955f }, { 116.899f, -1.622f, -71.987f } }, // bastok_mines -> bastok_mines
    { 2, "z2x0", 26, { -444.042f, -16.166f, -240.077f }, { 584.034f, -8.476f, 558.296f } }, // batallia_downs -> jugner_forest
    { 2, "z2x2", 54, { 479.955f, -0.786f, -363.913f }, { -39.230f, 21.178f, 635.328f } }, // batallia_downs -> rolanberry_fields
    { 2, "z2x4", 63, { 491.918f, 1.171f, -159.982f }, { -104.576f, -2.286f, 187.365f } }, // batallia_downs -> upper_jeuno
    { 2, "z2x6", 5, { -501.560f, -40.541f, 508.768f }, { 17.331f, -2.813f, -654.230f } }, // batallia_downs -> beaucedine_glacier
    { 2, "z2x8", 60, { -467.273f, -23.040f, 332.724f }, { -438.878f, -26.091f, 540.004f } }, // batallia_downs -> the_eldieme_necropolis
    { 2, "z2xa", 60, { -212.725f, -7.424f, 132.695f }, { -160.776f, -34.077f, 259.998f } }, // batallia_downs -> the_eldieme_necropolis
    { 2, "z2xc", 60, { 52.695f, 0.348f, 132.701f }, { 339.992f, -50.075f, 321.016f } }, // batallia_downs -> the_eldieme_necropolis
    { 2, "z2xe", 60, { -135.321f, -7.435f, -15.526f }, { 59.989f, -34.062f, 160.973f } }, // batallia_downs -> the_eldieme_necropolis
    { 2, "z2xg", 60, { -224.545f, -23.550f, -64.537f }, { -300.010f, -26.100f, 119.191f } }, // batallia_downs -> the_eldieme_necropolis
    { 2, "z2xi", 60, { 132.648f, 8.566f, -372.663f }, { 420.035f, -58.114f, -119.510f } }, // batallia_downs -> the_eldieme_necropolis
    { 2, "z2xk", 60, { 162.950f, 21.998f, -605.297f }, { 439.955f, -49.607f, -300.015f } }, // batallia_downs -> the_eldieme_necropolis
    { 2, "z2xm", 60, { -695.363f, -15.756f, 175.332f }, { -558.931f, -18.096f, 99.999f } }, // batallia_downs -> the_eldieme_necropolis
    { 3, "z430", 44, { -300.088f, -1.085f, 96.044f }, { 578.786f, 23.416f, -376.731f } }, // beadeaux -> pashhow_marshlands
    { 3, "z432", 52, { 384.501f, 36.717f, 19.617f }, { 337.901f, 38.091f, 20.087f } }, // beadeaux -> qulun_dome
    { 3, "z434", 52, { 260.002f, 29.129f, 1.730f }, { 259.988f, 38.363f, 42.943f } }, // beadeaux -> qulun_dome
    { 3, "z436", 52, { -31.975f, 20.859f, 59.829f }, { 2.887f, 22.372f, 59.957f } }, // beadeaux -> qulun_dome
    { 4, "z060", 62, { -677.021f, 15.975f, -540.013f }, { 363.025f, 16.017f, -59.903f } }, // bearclaw_pinnacle -> uleguerand_range
    { 4, "z062", 62, { -820.016f, -41.017f, -79.066f }, { 420.024f, -40.006f, 198.498f } }, // bearclaw_pinnacle -> uleguerand_range
    { 4, "z064", 62, { -798.984f, -105.026f, 620.020f }, { 60.015f, -103.627f, 440.661f } }, // bearclaw_pinnacle -> uleguerand_range
    { 4, "z066", 62, { 116.984f, -197.114f, 660.044f }, { 79.508f, -196.004f, 179.999f } }, // bearclaw_pinnacle -> uleguerand_range
    { 4, "z068", 62, { -523.003f, -1.031f, -899.966f }, { -202.872f, -7.470f, -60.003f } }, // bearclaw_pinnacle -> uleguerand_range
    { 4, "z06a", 62, { -203.003f, -113.417f, -99.965f }, { 179.994f, -227.801f, 118.492f } }, // bearclaw_pinnacle -> uleguerand_range
    { 5, "z330", 53, { -542.044f, -44.593f, -378.674f }, { 302.778f, -68.131f, 257.759f } }, // beaucedine_glacier -> ranguemont_pass
    { 5, "z332", 69, { -251.957f, -86.893f, 260.655f }, { 596.626f, -2.495f, -259.979f } }, // beaucedine_glacier -> xarcabard
    { 5, "z334", 2, { 18.084f, -4.298f, -658.120f }, { -500.451f, -39.710f, 504.894f } }, // beaucedine_glacier -> batallia_downs
    { 5, "z336", 19, { 280.020f, 15.917f, 571.937f }, { -180.003f, -25.671f, -196.945f } }, // beaucedine_glacier -> feiyin
    { 5, "z338", 48, { 238.826f, 5.207f, -20.012f }, { 402.473f, -10.330f, -19.984f } }, // beaucedine_glacier -> psoxja
    { 5, "z33a", 48, { 60.002f, 5.568f, -361.118f }, { 220.011f, -10.344f, -277.490f } }, // beaucedine_glacier -> psoxja
    { 5, "z33c", 48, { 100.005f, -14.568f, 161.199f }, { 179.977f, -10.340f, 237.494f } }, // beaucedine_glacier -> psoxja
    { 5, "z33e", 48, { -201.163f, -34.923f, -219.982f }, { -237.472f, 5.695f, -259.995f } }, // beaucedine_glacier -> psoxja
    { 5, "z33g", 48, { -19.975f, -55.085f, -38.825f }, { -179.986f, -10.417f, -82.495f } }, // beaucedine_glacier -> psoxja
    { 5, "z33i", 48, { -339.952f, -95.082f, 161.198f }, { -299.995f, -10.321f, 197.504f } }, // beaucedine_glacier -> psoxja
    { 6, "z3j0", 50, { 361.024f, 22.103f, -60.001f }, { -638.714f, 16.865f, 459.966f } }, // behemoths_dominion -> qufim_island
    { 7, "z4n0", 12, { 99.973f, -27.768f, 75.035f }, { 14.872f, 8.918f, 24.002f } }, // bostaunieux_oubliette -> chateau_doraguille
    { 7, "z4n2", 67, { -379.996f, -11.723f, -239.562f }, { -712.746f, -40.500f, 18.408f } }, // bostaunieux_oubliette -> west_ronfaure
    { 8, "z350", 30, { -218.710f, -3.046f, -328.023f }, { 20.370f, -21.104f, 275.782f } }, // cape_teriggan -> kuftal_tunnel
    { 8, "z352", 65, { 239.925f, -3.197f, -180.056f }, { 45.250f, -2.115f, -140.562f } }, // cape_teriggan -> valley_of_sorrows
    { 8, "z354", 65, { 319.969f, -2.942f, -59.997f }, { -231.231f, -2.672f, -19.154f } }, // cape_teriggan -> valley_of_sorrows
    { 8, "z356", 24, { 260.023f, 4.918f, 440.024f }, { -260.013f, -21.802f, -276.352f } }, // cape_teriggan -> gustav_tunnel
    { 8, "z358", 14, { -290.939f, -12.670f, 540.090f }, { -399.541f, -1.697f, -420.000f } }, // cape_teriggan -> cloister_of_gales
    { 9, "z020", 26, { 0.786f, -10.312f, -819.851f }, { 341.844f, -5.005f, 15.117f } }, // carpenters_landing -> jugner_forest
    { 9, "z022", 26, { -420.264f, -10.153f, -560.076f }, { -536.152f, 1.163f, 336.587f } }, // carpenters_landing -> jugner_forest
    { 9, "z024", 40, { -479.706f, -14.351f, 672.851f }, { -127.472f, 10.500f, 195.478f } }, // carpenters_landing -> northern_san_doria
    { 10, "z4h0", 69, { 414.951f, -16.608f, -19.995f }, { -433.249f, -48.742f, 20.010f } }, // castle_zvahl_baileys -> xarcabard
    { 10, "z4h2", 11, { -185.026f, -39.497f, 20.000f }, { 62.014f, -1.907f, -19.989f } }, // castle_zvahl_baileys -> castle_zvahl_keep
    { 11, "z4i0", 10, { 64.947f, -4.505f, -20.005f }, { -181.969f, -35.542f, 19.995f } }, // castle_zvahl_keep -> castle_zvahl_baileys
    { 12, "z6h2", 7, { 12.495f, 6.974f, 24.047f }, { 99.978f, -25.647f, 72.867f } }, // chateau_doraguille -> bostaunieux_oubliette
    { 13, "z5n0", 19, { 500.039f, -4.622f, 519.998f }, { 99.980f, -1.768f, 275.993f } }, // cloister_of_frost -> feiyin
    { 13, "z5n2", 19, { -453.019f, -23.037f, -399.995f }, { 241.998f, -30.236f, 159.991f } }, // cloister_of_frost -> feiyin
    { 14, "z5l0", 8, { -403.028f, -3.794f, -420.001f }, { -294.009f, -12.278f, 539.901f } }, // cloister_of_gales -> cape_teriggan
    { 15, "z5h0", 54, { 380.064f, -35.332f, 6.945f }, { -381.747f, -31.068f, -788.092f } }, // crawlers_nest -> rolanberry_fields
    { 15, "z5h2", 54, { 87.469f, -3.590f, 380.545f }, { -788.664f, -39.278f, -502.067f } }, // crawlers_nest -> rolanberry_fields
    { 16, "z5b0", 58, { 0.228f, -6.431f, -0.011f }, { -601.433f, 35.204f, -520.031f } }, // dangruf_wadi -> south_gustaberg
    { 16, "z5b2", 39, { 7.124f, -6.431f, 619.315f }, { -694.542f, 93.097f, 314.168f } }, // dangruf_wadi -> north_gustaberg
    { 17, "z450", 26, { 219.470f, -4.470f, 0.038f }, { -239.556f, -10.381f, -591.281f } }, // davoi -> jugner_forest
    { 17, "z452", 37, { 279.002f, 2.534f, -18.078f }, { 261.354f, -8.792f, 23.124f } }, // davoi -> monastic_cavern
    { 17, "z454", 37, { 177.907f, 2.807f, -241.380f }, { 203.232f, -17.416f, -260.029f } }, // davoi -> monastic_cavern
    { 17, "z456", 37, { -22.126f, 3.042f, -82.941f }, { -43.718f, -18.034f, -101.104f } }, // davoi -> monastic_cavern
    { 17, "z458", 37, { 57.810f, 3.393f, -362.412f }, { 37.269f, -17.565f, -380.190f } }, // davoi -> monastic_cavern
    { 17, "z45a", 37, { 93.208f, 1.734f, -162.222f }, { 77.537f, -17.565f, -180.037f } }, // davoi -> monastic_cavern
    { 18, "z2t0", 67, { -30.050f, -58.027f, 140.034f }, { -24.427f, -53.107f, 140.000f } }, // east_ronfaure -> west_ronfaure
    { 18, "z2t2", 59, { 79.181f, -70.089f, 280.841f }, { 110.234f, -2.127f, -54.223f } }, // east_ronfaure -> southern_san_doria
    { 18, "z2t4", 67, { 56.140f, -37.462f, -199.961f }, { 83.913f, -26.756f, -200.033f } }, // east_ronfaure -> west_ronfaure
    { 18, "z2t6", 27, { 199.982f, -8.500f, -544.574f }, { -129.996f, -2.529f, 256.499f } }, // east_ronfaure -> king_ranperres_tomb
    { 18, "z2t8", 27, { 661.624f, -21.974f, -595.631f }, { 57.415f, 5.482f, 300.784f } }, // east_ronfaure -> king_ranperres_tomb
    { 18, "z2ta", 53, { 821.681f, -68.003f, 666.443f }, { -139.986f, 2.162f, -321.508f } }, // east_ronfaure -> ranguemont_pass
    { 19, "z5o0", 5, { -179.993f, -28.770f, -199.963f }, { 280.025f, 17.881f, 568.587f } }, // feiyin -> beaucedine_glacier
    { 19, "z5o2", 49, { 244.965f, -26.953f, 59.998f }, { -241.046f, -25.860f, 19.991f } }, // feiyin -> qubia_arena
    { 19, "z5o4", 49, { 264.944f, -31.225f, -70.021f }, { -62.095f, -30.074f, -80.027f } }, // feiyin -> qubia_arena
    { 19, "z5o6", 13, { 100.007f, -4.454f, 280.023f }, { 499.993f, -1.696f, 523.343f } }, // feiyin -> cloister_of_frost
    { 19, "z5o8", 13, { 245.790f, -31.265f, 159.982f }, { -449.500f, -21.936f, -399.976f } }, // feiyin -> cloister_of_frost
    { 20, "z3x0", 22, { -172.091f, -23.874f, 16.925f }, { 125.852f, -22.097f, 180.403f } }, // fort_ghelsba -> ghelsba_outpost
    { 20, "z3x2", 70, { 225.670f, -87.001f, 18.620f }, { 276.235f, -42.359f, 149.944f } }, // fort_ghelsba -> yughott_grotto
    { 20, "z3x4", 70, { 232.903f, -47.029f, 101.886f }, { 295.374f, -26.691f, 249.657f } }, // fort_ghelsba -> yughott_grotto
    { 20, "z3x6", 70, { 11.523f, -23.930f, -108.084f }, { 55.237f, -14.923f, 70.061f } }, // fort_ghelsba -> yughott_grotto
    { 21, "z5k0", 56, { -380.015f, -15.506f, 400.996f }, { -103.991f, -25.956f, -425.221f } }, // garlaige_citadel -> sauromugue_champaign
    { 21, "z5k2", 56, { 20.000f, -21.596f, 440.979f }, { 264.002f, -1.748f, -387.444f } }, // garlaige_citadel -> sauromugue_champaign
    { 22, "z3w0", 67, { 99.723f, -2.166f, -45.669f }, { -738.178f, -67.173f, 619.325f } }, // ghelsba_outpost -> west_ronfaure
    { 22, "z3w2", 70, { -7.915f, -2.391f, -60.877f }, { -255.961f, -2.711f, -69.828f } }, // ghelsba_outpost -> yughott_grotto
    { 22, "z3w4", 20, { 130.046f, -22.812f, 181.572f }, { -161.497f, -21.977f, 19.985f } }, // ghelsba_outpost -> fort_ghelsba
    { 23, "z5g0", 28, { 44.028f, -71.118f, -340.120f }, { 703.532f, 17.044f, 216.502f } }, // gusgen_mines -> konschtat_highlands
    { 23, "z5g2", 41, { 100.204f, -63.562f, -240.494f }, { -372.562f, -12.814f, 462.226f } }, // gusgen_mines -> oldton_movalpolos
    { 24, "z5w0", 8, { -260.017f, -23.161f, -280.011f }, { 260.398f, 5.823f, 435.661f } }, // gustav_tunnel -> cape_teriggan
    { 24, "z5w2", 64, { 276.725f, -52.898f, 99.985f }, { -772.018f, -9.873f, 19.101f } }, // gustav_tunnel -> valkurm_dunes
    { 25, "z3v0", 70, { -540.003f, 156.710f, -209.995f }, { 439.814f, -42.481f, 169.755f } }, // horlais_peak -> yughott_grotto
    { 25, "z3v2", 70, { 439.943f, -43.222f, 69.988f }, { 437.235f, -42.063f, 68.564f } }, // horlais_peak -> yughott_grotto
    { 26, "z2w0", 31, { -599.998f, -16.683f, -440.077f }, { 795.118f, 28.221f, -39.978f } }, // jugner_forest -> la_theine_plateau
    { 26, "z2w2", 2, { 591.936f, -15.294f, 560.095f }, { -439.393f, -11.765f, -239.958f } }, // jugner_forest -> batallia_downs
    { 26, "z2w4", 27, { -340.908f, -8.244f, 465.750f }, { 242.012f, 5.305f, 340.059f } }, // jugner_forest -> king_ranperres_tomb
    { 26, "z2w6", 17, { -240.440f, -16.683f, -597.493f }, { 218.468f, -2.302f, -3.871f } }, // jugner_forest -> davoi
    { 26, "z2w8", 9, { 344.389f, -6.769f, 8.197f }, { 6.509f, -9.163f, -819.333f } }, // jugner_forest -> carpenters_landing
    { 26, "z2wa", 9, { -538.898f, -0.164f, 340.548f }, { -419.796f, -8.943f, -554.553f } }, // jugner_forest -> carpenters_landing
    { 27, "z5a0", 18, { -130.011f, -3.772f, 260.750f }, { 200.015f, -3.187f, -536.074f } }, // king_ranperres_tomb -> east_ronfaure
    { 27, "z5a2", 18, { 59.815f, 4.162f, 305.710f }, { 660.078f, -21.883f, -588.047f } }, // king_ranperres_tomb -> east_ronfaure
    { 27, "z5a4", 26, { 250.585f, 3.163f, 340.224f }, { -339.471f, -6.782f, 462.074f } }, // king_ranperres_tomb -> jugner_forest
    { 28, "z300", 39, { 101.199f, -77.595f, -611.982f }, { -518.867f, 35.538f, 588.640f } }, // konschtat_highlands -> north_gustaberg
    { 28, "z302", 44, { 520.100f, 26.451f, 752.858f }, { -543.423f, 22.197f, -647.550f } }, // konschtat_highlands -> pashhow_marshlands
    { 28, "z304", 64, { -160.469f, 64.883f, 887.731f }, { 919.989f, -2.101f, -436.816f } }, // konschtat_highlands -> valkurm_dunes
    { 28, "z306", 23, { 707.646f, 16.174f, 217.545f }, { 45.982f, -69.651f, -340.094f } }, // konschtat_highlands -> gusgen_mines
    { 29, "z4t0", 71, { 459.979f, -42.936f, 156.973f }, { -270.707f, 14.159f, -20.268f } }, // korroloka_tunnel -> zeruhn_mines
    { 29, "z4t4", 68, { -523.020f, -33.357f, 340.048f }, { 676.280f, 12.742f, -99.425f } }, // korroloka_tunnel -> western_altepa_desert
    { 30, "z4u0", 68, { -20.034f, -23.995f, -245.611f }, { -19.901f, 13.607f, 440.058f } }, // kuftal_tunnel -> western_altepa_desert
    { 30, "z4u2", 8, { 20.418f, -23.369f, 280.014f }, { -219.149f, -1.742f, -324.096f } }, // kuftal_tunnel -> cape_teriggan
    { 31, "z2u0", 67, { -558.569f, -7.049f, 688.049f }, { -559.963f, -7.062f, -602.479f } }, // la_theine_plateau -> west_ronfaure
    { 31, "z2u2", 26, { 801.831f, 24.326f, -37.618f }, { -583.857f, -9.344f, -441.110f } }, // la_theine_plateau -> jugner_forest
    { 31, "z2u4", 64, { 160.169f, 24.326f, -764.007f }, { 760.069f, -9.949f, 409.269f } }, // la_theine_plateau -> valkurm_dunes
    { 31, "z2u6", 42, { -276.649f, 20.594f, 99.618f }, { -76.839f, -1.696f, 659.969f } }, // la_theine_plateau -> ordelles_caves
    { 31, "z2u8", 42, { -60.125f, 27.231f, 148.001f }, { 179.906f, 30.349f, 596.605f } }, // la_theine_plateau -> ordelles_caves
    { 31, "z2ua", 42, { 59.001f, 36.459f, -312.493f }, { -200.326f, -29.608f, -219.847f } }, // la_theine_plateau -> ordelles_caves
    { 32, "z540", 50, { 459.993f, -4.880f, -106.484f }, { -286.271f, -21.619f, 320.084f } }, // lower_delkfutts_tower -> qufim_island
    { 33, "z6t0", 54, { -123.065f, -4.435f, -200.691f }, { 339.741f, 21.798f, 608.166f } }, // lower_jeuno -> rolanberry_fields
    { 33, "z6t2", 63, { 0.177f, -6.280f, 59.589f }, { 7.042f, -0.642f, -53.100f } }, // lower_jeuno -> upper_jeuno
    { 33, "z6t4", 46, { 29.694f, -3.019f, 41.444f }, { -150.730f, -3.899f, -19.900f } }, // lower_jeuno -> port_jeuno
    { 33, "zmru", 33, { 43.944f, -9.359f, 88.580f }, { 42.500f, -6.733f, 86.074f } }, // lower_jeuno -> lower_jeuno
    { 34, "z3b2", 56, { -454.593f, 23.968f, 661.763f }, { 520.391f, -15.885f, -502.917f } }, // meriphataud_mountains -> sauromugue_champaign
    { 35, "z6l0", 0, { -6.175f, -2.966f, -0.008f }, { -208.918f, -11.654f, 0.020f } }, // metalworks -> bastok_markets
    { 36, "z0d0", 38, { -119.955f, -123.476f, -619.984f }, { 451.895f, 26.214f, -19.782f } }, // mine_shaft_2716 -> newton_movalpolos
    { 36, "z0d2", 38, { -158.309f, 176.935f, 500.083f }, { 215.991f, 18.071f, 185.113f } }, // mine_shaft_2716 -> newton_movalpolos
    { 37, "z460", 17, { 262.959f, -10.803f, 19.936f }, { 282.292f, 2.498f, -17.908f } }, // monastic_cavern -> davoi
    { 37, "z462", 17, { 200.040f, -19.282f, -260.230f }, { 177.745f, 2.918f, -238.573f } }, // monastic_cavern -> davoi
    { 37, "z464", 17, { -40.076f, -19.404f, -100.113f }, { -22.086f, 3.454f, -80.150f } }, // monastic_cavern -> davoi
    { 37, "z466", 17, { 40.040f, -19.277f, -380.068f }, { 57.952f, 3.204f, -359.422f } }, // monastic_cavern -> davoi
    { 37, "z468", 17, { 79.993f, -19.133f, -180.071f }, { 93.179f, 2.233f, -158.973f } }, // monastic_cavern -> davoi
    { 38, "z0c0", 41, { -264.792f, 9.903f, 180.392f }, { 70.956f, 5.990f, 139.843f } }, // newton_movalpolos -> oldton_movalpolos
    { 38, "z0c2", 41, { -219.790f, 8.775f, 40.947f }, { 140.447f, 5.236f, -8.471f } }, // newton_movalpolos -> oldton_movalpolos
    { 38, "z0c4", 41, { -144.604f, 9.139f, -19.511f }, { 244.542f, 9.962f, -60.040f } }, // newton_movalpolos -> oldton_movalpolos
    { 38, "z0c6", 41, { -198.923f, 4.799f, -60.046f }, { 195.901f, 6.033f, -140.140f } }, // newton_movalpolos -> oldton_movalpolos
    { 38, "z0c8", 41, { -259.934f, 9.171f, -120.907f }, { 99.852f, 14.249f, -155.918f } }, // newton_movalpolos -> oldton_movalpolos
    { 38, "z0ca", 41, { -359.771f, 4.964f, -179.999f }, { -5.107f, 5.531f, -219.906f } }, // newton_movalpolos -> oldton_movalpolos
    { 38, "z0cc", 36, { 454.912f, 25.132f, -19.355f }, { -116.599f, -122.103f, -620.010f } }, // newton_movalpolos -> mine_shaft_2716
    { 38, "z0ce", 36, { 218.126f, 17.189f, 187.428f }, { -155.302f, 178.261f, 500.121f } }, // newton_movalpolos -> mine_shaft_2716
    { 39, "z2y0", 45, { 660.046f, -3.085f, 302.725f }, { 142.002f, 4.969f, -2.008f } }, // north_gustaberg -> port_bastok
    { 39, "z2y2", 58, { 0.735f, -5.555f, -79.065f }, { 0.840f, -5.027f, 76.838f } }, // north_gustaberg -> south_gustaberg
    { 39, "z2y4", 58, { -440.639f, 33.094f, -276.308f }, { -440.502f, 35.486f, -121.753f } }, // north_gustaberg -> south_gustaberg
    { 39, "z2y6", 28, { -518.828f, 33.034f, 592.074f }, { 101.543f, -75.453f, -607.531f } }, // north_gustaberg -> konschtat_highlands
    { 39, "z2y8", 43, { 497.899f, -37.517f, 1174.924f }, { 4.923f, -2.383f, 59.551f } }, // north_gustaberg -> palborough_mines
    { 39, "z2ya", 16, { -697.012f, 92.175f, 311.829f }, { 2.871f, -2.986f, 619.342f } }, // north_gustaberg -> dangruf_wadi
    { 39, "z2yc", 41, { 580.986f, -17.809f, 695.899f }, { -322.031f, 6.251f, -259.946f } }, // north_gustaberg -> oldton_movalpolos
    { 39, "z2ye", 41, { 461.255f, -8.139f, 736.063f }, { -304.061f, -8.651f, -99.272f } }, // north_gustaberg -> oldton_movalpolos
    { 40, "z6f0", 59, { -0.107f, -7.068f, -36.133f }, { -0.004f, -4.182f, 54.388f } }, // northern_san_doria -> southern_san_doria
    { 40, "z6f2", 67, { -252.158f, 1.663f, 43.913f }, { -172.186f, -64.596f, 379.998f } }, // northern_san_doria -> west_ronfaure
    { 40, "zmr2", 40, { 134.995f, -7.068f, -8.439f }, { 132.764f, -2.320f, -6.178f } }, // northern_san_doria -> northern_san_doria
    { 40, "z6f6", 47, { -123.510f, 8.289f, 270.516f }, { -107.682f, -10.301f, -132.215f } }, // northern_san_doria -> port_san_doria
    { 40, "z6f8", 67, { -238.702f, -9.433f, 105.961f }, { -180.473f, -66.650f, 419.995f } }, // northern_san_doria -> west_ronfaure
    { 40, "z6fa", 9, { -123.566f, 9.966f, 192.841f }, { -479.621f, -8.141f, 665.350f } }, // northern_san_doria -> carpenters_landing
    { 41, "z0b0", 39, { -325.112f, 4.409f, -259.658f }, { 575.589f, -16.677f, 692.864f } }, // oldton_movalpolos -> north_gustaberg
    { 41, "z0b2", 39, { -307.079f, -10.849f, -100.008f }, { 455.859f, -6.690f, 733.027f } }, // oldton_movalpolos -> north_gustaberg
    { 41, "z0b4", 23, { -375.326f, -14.094f, 464.797f }, { 100.007f, -61.630f, -237.441f } }, // oldton_movalpolos -> gusgen_mines
    { 41, "z0b6", 38, { 73.896f, 5.030f, 139.753f }, { -261.858f, 10.858f, 180.559f } }, // oldton_movalpolos -> newton_movalpolos
    { 41, "z0b8", 38, { 139.913f, 5.031f, -5.051f }, { -220.031f, 10.065f, 43.605f } }, // oldton_movalpolos -> newton_movalpolos
    { 41, "z0ba", 38, { 247.604f, 8.701f, -59.960f }, { -141.883f, 10.737f, -19.373f } }, // oldton_movalpolos -> newton_movalpolos
    { 41, "z0bc", 38, { 199.017f, 5.050f, -140.129f }, { -196.066f, 6.088f, -59.949f } }, // oldton_movalpolos -> newton_movalpolos
    { 41, "z0be", 38, { 100.132f, 12.877f, -158.626f }, { -260.004f, 10.148f, -123.785f } }, // oldton_movalpolos -> newton_movalpolos
    { 41, "z0bg", 38, { -2.339f, 4.788f, -219.733f }, { -356.944f, 6.047f, -179.974f } }, // oldton_movalpolos -> newton_movalpolos
    { 42, "z5d0", 31, { -74.082f, -4.103f, 659.997f }, { -272.118f, 21.715f, 98.859f } }, // ordelles_caves -> la_theine_plateau
    { 42, "z5d2", 31, { 180.034f, 28.075f, 600.112f }, { -59.413f, 28.699f, 151.634f } }, // ordelles_caves -> la_theine_plateau
    { 42, "z5d4", 31, { -203.476f, -31.924f, -219.995f }, { 60.020f, 37.761f, -316.183f } }, // ordelles_caves -> la_theine_plateau
    { 43, "z3z0", 39, { 1.494f, -3.051f, 59.893f }, { 495.999f, -36.647f, 1172.910f } }, // palborough_mines -> north_gustaberg
    { 43, "z3z2", 66, { 117.365f, -43.612f, -140.074f }, { -361.434f, 101.798f, -259.996f } }, // palborough_mines -> waughroon_shrine
    { 43, "z3z4", 66, { 180.841f, -42.417f, -73.497f }, { 340.017f, -118.107f, 277.484f } }, // palborough_mines -> waughroon_shrine
    { 44, "z310", 28, { -543.870f, 20.719f, -651.966f }, { 521.922f, 28.361f, 747.850f } }, // pashhow_marshlands -> konschtat_highlands
    { 44, "z312", 54, { 551.257f, 20.719f, 697.035f }, { -117.506f, -3.282f, -920.604f } }, // pashhow_marshlands -> rolanberry_fields
    { 44, "z314", 3, { 582.492f, 21.080f, -377.871f }, { -297.109f, 0.008f, 96.002f } }, // pashhow_marshlands -> beadeaux
    { 45, "z6k0", 39, { 150.300f, 5.934f, 6.330f }, { 660.004f, -2.478f, 306.236f } }, // port_bastok -> north_gustaberg
    { 45, "z6k2", 0, { -193.452f, 0.969f, -84.046f }, { -233.879f, -2.224f, 86.783f } }, // port_bastok -> bastok_markets
    { 45, "zmri", 45, { 59.970f, 5.919f, -252.825f }, { 59.999f, 3.395f, -239.997f } }, // port_bastok -> port_bastok
    { 46, "z6u0", 56, { 54.979f, -3.629f, -0.019f }, { -574.647f, -0.680f, 399.974f } }, // port_jeuno -> sauromugue_champaign
    { 46, "z6u2", 33, { -150.994f, -6.324f, -22.820f }, { 27.891f, -2.635f, 42.423f } }, // port_jeuno -> lower_jeuno
    { 46, "z6u4", 50, { -157.114f, 9.878f, 100.055f }, { 139.997f, 8.903f, -476.956f } }, // port_jeuno -> qufim_island
    { 46, "zmrs", 46, { -197.560f, -8.546f, 0.005f }, { -195.028f, -6.095f, 0.008f } }, // port_jeuno -> port_jeuno
    { 47, "z6g0", 40, { -111.802f, -11.876f, -136.498f }, { -125.375f, 10.371f, 268.640f } }, // port_san_doria -> northern_san_doria
    { 47, "zmr4", 47, { 83.260f, -19.486f, -139.282f }, { 79.362f, -18.173f, -135.450f } }, // port_san_doria -> port_san_doria
    { 48, "z090", 5, { 404.925f, -11.876f, -20.008f }, { 242.292f, 4.950f, -20.005f } }, // psoxja -> beaucedine_glacier
    { 48, "zi90", 48, { -150.019f, -3.121f, 50.043f }, { -29.956f, -1.903f, 212.521f } }, // psoxja -> psoxja
    { 48, "z092", 5, { 220.053f, -11.916f, -274.952f }, { 60.008f, 4.950f, -357.679f } }, // psoxja -> beaucedine_glacier
    { 48, "zi92", 48, { -29.994f, -3.440f, 210.000f }, { -150.006f, -1.982f, 47.486f } }, // psoxja -> psoxja
    { 48, "z094", 5, { 180.013f, -11.992f, 234.996f }, { 100.011f, -15.050f, 157.695f } }, // psoxja -> beaucedine_glacier
    { 48, "zi94", 48, { -169.960f, -3.361f, 9.953f }, { -52.472f, -2.022f, 170.008f } }, // psoxja -> psoxja
    { 48, "z096", 5, { -235.011f, 4.119f, -259.985f }, { -197.717f, -35.050f, -219.995f } }, // psoxja -> beaucedine_glacier
    { 48, "zi96", 48, { -50.001f, -3.156f, 169.955f }, { -167.514f, -2.009f, 9.987f } }, // psoxja -> psoxja
    { 48, "z098", 5, { -179.989f, -11.938f, -85.020f }, { -19.996f, -55.050f, -42.291f } }, // psoxja -> beaucedine_glacier
    { 48, "zi98", 48, { -110.000f, -3.418f, 30.007f }, { 12.486f, -1.963f, 189.982f } }, // psoxja -> psoxja
    { 48, "z09a", 5, { -299.999f, -11.983f, 194.992f }, { -339.974f, -95.050f, 157.732f } }, // psoxja -> beaucedine_glacier
    { 48, "zi9a", 48, { 10.013f, -3.350f, 189.982f }, { -112.500f, -1.963f, 30.015f } }, // psoxja -> psoxja
    { 48, "z09c", 48, { 14.978f, -2.967f, 230.000f }, { 132.039f, -2.159f, 69.998f } }, // psoxja -> psoxja
    { 48, "zi9c", 48, { -29.992f, -3.018f, -70.015f }, { 90.034f, -1.980f, 52.504f } }, // psoxja -> psoxja
    { 48, "z09e", 48, { 135.039f, -3.555f, 70.033f }, { 12.055f, -1.981f, 229.969f } }, // psoxja -> psoxja
    { 48, "zi9e", 48, { 89.974f, -3.204f, 49.990f }, { -30.181f, -1.500f, -67.082f } }, // psoxja -> psoxja
    { 48, "z09g", 48, { 135.050f, -3.196f, 50.038f }, { -49.986f, -2.027f, 211.994f } }, // psoxja -> psoxja
    { 48, "zi9g", 61, { -60.000f, 36.986f, 1.078f }, { -300.000f, -1.500f, -219.928f } }, // psoxja -> the_shrouded_maw
    { 48, "z09i", 48, { -50.005f, -3.141f, 214.952f }, { 131.994f, -2.165f, 50.014f } }, // psoxja -> psoxja
    { 48, "zi9i", 61, { 20.000f, 36.769f, -15.073f }, { -179.683f, 2.250f, -296.610f } }, // psoxja -> the_shrouded_maw
    { 48, "z09k", 48, { -69.997f, -3.693f, 214.950f }, { 30.009f, -1.727f, 147.993f } }, // psoxja -> psoxja
    { 48, "z09m", 48, { 30.033f, -3.381f, 144.979f }, { -70.002f, -2.123f, 211.975f } }, // psoxja -> psoxja
    { 48, "z09o", 48, { 14.955f, -3.033f, 209.989f }, { 10.013f, -1.745f, 147.996f } }, // psoxja -> psoxja
    { 48, "z09q", 48, { 10.013f, -3.439f, 144.969f }, { 11.977f, -1.930f, 210.019f } }, // psoxja -> psoxja
    { 48, "z09s", 48, { 15.029f, -3.027f, 70.045f }, { 11.971f, -1.949f, -49.977f } }, // psoxja -> psoxja
    { 48, "z09u", 48, { 14.984f, -3.031f, -50.011f }, { 12.008f, -1.928f, 70.000f } }, // psoxja -> psoxja
    { 48, "z09w", 48, { 15.027f, -3.076f, 50.016f }, { 12.004f, -1.964f, -70.009f } }, // psoxja -> psoxja
    { 48, "z09y", 48, { 15.022f, -3.024f, -69.999f }, { 12.011f, -1.956f, 49.986f } }, // psoxja -> psoxja
    { 49, "z5q0", 19, { -243.979f, -27.156f, 19.998f }, { 242.074f, -25.860f, 60.014f } }, // qubia_arena -> feiyin
    { 49, "z5q2", 19, { -65.027f, -31.190f, -80.020f }, { 262.011f, -30.115f, -69.998f } }, // qubia_arena -> feiyin
    { 50, "z3i0", 46, { 140.004f, 5.979f, -480.004f }, { -158.194f, 10.315f, 97.573f } }, // qufim_island -> port_jeuno
    { 50, "z3i2", 6, { -642.015f, 13.918f, 459.993f }, { 358.134f, 24.806f, -60.001f } }, // qufim_island -> behemoths_dominion
    { 50, "z3i4", 32, { -289.882f, -26.699f, 320.036f }, { 460.022f, -1.770f, -103.442f } }, // qufim_island -> lower_delkfutts_tower
    { 51, "z5s4", 68, { 180.010f, -12.268f, -145.070f }, { 179.988f, 16.043f, -281.511f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5s6", 68, { -740.003f, -20.211f, -518.989f }, { -740.000f, -11.967f, -761.537f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5sa", 68, { 420.065f, -10.161f, -883.002f }, { -138.784f, 8.934f, -332.049f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5sc", 68, { -286.968f, -10.436f, -141.236f }, { -325.234f, 8.777f, -220.852f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5se", 68, { 324.022f, -10.514f, 60.323f }, { 220.071f, 14.204f, 13.230f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5sg", 68, { -59.992f, -20.009f, 259.977f }, { -20.001f, 23.951f, 201.725f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5si", 68, { -376.956f, -1.988f, -297.505f }, { -844.734f, 8.842f, -540.749f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5sk", 68, { -806.639f, -1.941f, -259.527f }, { -883.969f, 8.776f, -420.910f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5sm", 68, { -587.853f, -2.493f, 743.779f }, { -379.069f, 14.444f, 186.901f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5so", 68, { -344.133f, -3.209f, 488.583f }, { -492.920f, 13.869f, 101.989f } }, // quicksand_caves -> western_altepa_desert
    { 51, "z5sw", 68, { -384.968f, -4.019f, 860.009f }, { -283.003f, 15.913f, 299.964f } }, // quicksand_caves -> western_altepa_desert
    { 52, "z440", 3, { 340.763f, 36.669f, 20.085f }, { 387.382f, 38.029f, 19.694f } }, // qulun_dome -> beadeaux
    { 52, "z442", 3, { 260.018f, 36.672f, 40.049f }, { 259.988f, 30.447f, -0.811f } }, // qulun_dome -> beadeaux
    { 52, "z444", 3, { -0.012f, 20.602f, 60.009f }, { -34.844f, 22.357f, 59.775f } }, // qulun_dome -> beadeaux
    { 53, "z4m0", 18, { -140.044f, 0.000f, -324.570f }, { 818.507f, -66.774f, 659.680f } }, // ranguemont_pass -> east_ronfaure
    { 53, "z4m2", 5, { 305.885f, -70.470f, 258.022f }, { -538.233f, -42.189f, -377.391f } }, // ranguemont_pass -> beaucedine_glacier
    { 54, "z320", 44, { -124.192f, -7.558f, -920.091f }, { 547.841f, 23.192f, 696.323f } }, // rolanberry_fields -> pashhow_marshlands
    { 54, "z322", 2, { -38.664f, 14.566f, 640.092f }, { 479.744f, 3.338f, -359.840f } }, // rolanberry_fields -> batallia_downs
    { 54, "z324", 56, { 376.860f, 16.399f, 480.032f }, { -475.679f, -3.228f, 201.675f } }, // rolanberry_fields -> sauromugue_champaign
    { 54, "z326", 33, { 340.051f, 17.423f, 613.388f }, { -121.659f, -2.053f, -198.247f } }, // rolanberry_fields -> lower_jeuno
    { 54, "z328", 15, { -381.995f, -32.113f, -791.740f }, { 380.617f, -34.610f, 4.581f } }, // rolanberry_fields -> crawlers_nest
    { 54, "z32a", 15, { -792.229f, -40.476f, -502.043f }, { 84.741f, -2.471f, 379.574f } }, // rolanberry_fields -> crawlers_nest
    { 55, "z6r0", 63, { -0.004f, -2.494f, -109.710f }, { 42.996f, -4.682f, -32.190f } }, // rulude_gardens -> upper_jeuno
    { 55, "zmrm", 55, { 48.989f, 17.190f, -79.994f }, { 46.477f, 9.307f, -72.806f } }, // rulude_gardens -> rulude_gardens
    { 56, "z3c0", 34, { 519.887f, -21.817f, -507.899f }, { -454.135f, 28.409f, 657.790f } }, // sauromugue_champaign -> meriphataud_mountains
    { 56, "z3c2", 54, { -480.019f, -9.175f, 200.836f }, { 372.582f, 19.363f, 475.631f } }, // sauromugue_champaign -> rolanberry_fields
    { 56, "z3c4", 46, { -579.985f, -3.881f, 399.839f }, { 52.497f, -1.579f, -0.004f } }, // sauromugue_champaign -> port_jeuno
    { 56, "z3c6", 21, { -104.001f, -27.307f, -427.826f }, { -380.035f, -13.548f, 398.032f } }, // sauromugue_champaign -> garlaige_citadel
    { 56, "z3c8", 21, { 263.991f, -3.402f, -390.048f }, { 19.991f, -19.566f, 438.008f } }, // sauromugue_champaign -> garlaige_citadel
    { 57, "z6w0", 64, { 16.895f, -19.333f, 104.284f }, { 60.989f, -4.898f, -151.001f } }, // selbina -> valkurm_dunes
    { 58, "z2z0", 1, { 580.030f, -3.225f, -301.760f }, { -16.039f, -4.217f, -132.804f } }, // south_gustaberg -> bastok_mines
    { 58, "z2z2", 0, { 260.000f, -3.225f, -180.000f }, { -363.536f, -12.108f, -183.525f } }, // south_gustaberg -> bastok_markets
    { 58, "z2z4", 39, { 0.877f, -6.763f, 80.156f }, { 0.020f, -4.409f, -75.405f } }, // south_gustaberg -> north_gustaberg
    { 58, "z2z6", 39, { -440.465f, 33.268f, -118.436f }, { -440.792f, 35.531f, -272.901f } }, // south_gustaberg -> north_gustaberg
    { 58, "z2z8", 16, { -605.340f, 33.826f, -520.223f }, { -4.025f, -4.449f, 0.016f } }, // south_gustaberg -> dangruf_wadi
    { 59, "z6e0", 18, { 113.458f, -4.079f, -57.351f }, { 86.131f, -65.817f, 273.861f } }, // southern_san_doria -> east_ronfaure
    { 59, "zmr0", 59, { 164.933f, -5.547f, 164.792f }, { 162.591f, -4.103f, 162.423f } }, // southern_san_doria -> southern_san_doria
    { 59, "z6e2", 67, { -113.372f, -4.075f, -57.418f }, { -125.880f, -64.637f, 274.100f } }, // southern_san_doria -> west_ronfaure
    { 59, "z6e4", 40, { 0.013f, -8.469f, 57.965f }, { 0.007f, -2.315f, -32.470f } }, // southern_san_doria -> northern_san_doria
    { 60, "z5f0", 2, { -555.012f, -20.914f, 99.998f }, { -693.609f, -14.583f, 173.590f } }, // the_eldieme_necropolis -> batallia_downs
    { 60, "z5f2", 2, { -434.959f, -28.154f, 540.002f }, { -464.853f, -22.563f, 335.136f } }, // the_eldieme_necropolis -> batallia_downs
    { 60, "z5f4", 2, { -165.031f, -36.024f, 260.003f }, { -214.550f, -6.542f, 134.555f } }, // the_eldieme_necropolis -> batallia_downs
    { 60, "z5f6", 2, { 340.011f, -52.117f, 324.996f }, { 54.594f, 0.978f, 134.594f } }, // the_eldieme_necropolis -> batallia_downs
    { 60, "z5f8", 2, { 60.012f, -36.354f, 164.979f }, { -133.604f, -6.624f, -13.814f } }, // the_eldieme_necropolis -> batallia_downs
    { 60, "z5fa", 2, { -300.006f, -28.084f, 115.014f }, { -226.393f, -22.628f, -66.378f } }, // the_eldieme_necropolis -> batallia_downs
    { 60, "z5fc", 2, { 420.008f, -60.092f, -122.008f }, { 134.402f, 9.438f, -374.405f } }, // the_eldieme_necropolis -> batallia_downs
    { 60, "z5fe", 2, { 441.989f, -51.914f, -299.991f }, { 165.521f, 22.218f, -603.006f } }, // the_eldieme_necropolis -> batallia_downs
    { 61, "z0a0", 48, { -300.000f, -4.075f, -215.250f }, { -60.000f, 38.504f, 4.981f } }, // the_shrouded_maw -> psoxja
    { 61, "z0a2", 48, { -180.020f, -0.336f, -291.250f }, { 20.000f, 38.500f, -11.005f } }, // the_shrouded_maw -> psoxja
    { 62, "z050", 69, { -299.951f, -45.216f, -605.658f }, { -136.287f, -23.268f, 137.302f } }, // uleguerand_range -> xarcabard
    { 62, "z052", 4, { 360.102f, 15.074f, -59.900f }, { -679.796f, 16.000f, -539.992f } }, // uleguerand_range -> bearclaw_pinnacle
    { 62, "z054", 4, { 420.134f, -40.825f, 196.059f }, { -819.917f, -39.987f, -82.521f } }, // uleguerand_range -> bearclaw_pinnacle
    { 62, "z056", 4, { 59.998f, -104.974f, 438.236f }, { -795.490f, -104.137f, 619.960f } }, // uleguerand_range -> bearclaw_pinnacle
    { 62, "z058", 4, { 81.956f, -196.429f, 179.876f }, { 119.997f, -195.490f, 660.017f } }, // uleguerand_range -> bearclaw_pinnacle
    { 62, "z05a", 4, { -200.076f, -8.687f, -60.120f }, { -519.513f, 0.541f, -899.992f } }, // uleguerand_range -> bearclaw_pinnacle
    { 62, "z05c", 4, { 180.004f, -228.953f, 121.050f }, { -199.494f, -112.470f, -100.018f } }, // uleguerand_range -> bearclaw_pinnacle
    { 63, "z6s0", 2, { -106.095f, -4.637f, 189.999f }, { 486.298f, 4.169f, -159.953f } }, // upper_jeuno -> batallia_downs
    { 63, "z6s2", 33, { 4.763f, -1.796f, -54.883f }, { 2.830f, -4.799f, 57.689f } }, // upper_jeuno -> lower_jeuno
    { 63, "z6s4", 55, { 46.000f, -6.542f, -30.915f }, { -0.025f, -1.585f, -107.260f } }, // upper_jeuno -> rulude_gardens
    { 63, "zmro", 63, { 49.180f, -9.642f, -82.946f }, { 47.798f, -6.556f, -80.568f } }, // upper_jeuno -> upper_jeuno
    { 64, "z2v0", 28, { 919.212f, -4.639f, -440.003f }, { -160.124f, 68.250f, 883.812f } }, // valkurm_dunes -> konschtat_highlands
    { 64, "z2v2", 31, { 758.323f, -11.992f, 412.168f }, { 159.989f, 28.406f, -760.190f } }, // valkurm_dunes -> la_theine_plateau
    { 64, "z2v4", 57, { 60.003f, -7.529f, -154.537f }, { 17.981f, -16.806f, 99.830f } }, // valkurm_dunes -> selbina
    { 64, "z2v6", 24, { -767.866f, -11.956f, 18.376f }, { 280.502f, -51.820f, 100.019f } }, // valkurm_dunes -> gustav_tunnel
    { 65, "z3k0", 8, { -239.077f, -3.098f, -19.953f }, { 315.644f, -1.517f, -60.633f } }, // valley_of_sorrows -> cape_teriggan
    { 65, "z3k2", 8, { 39.951f, -3.102f, -140.068f }, { 230.879f, -2.668f, -180.868f } }, // valley_of_sorrows -> cape_teriggan
    { 66, "z400", 43, { -364.006f, 101.224f, -259.955f }, { 114.483f, -41.944f, -140.014f } }, // waughroon_shrine -> palborough_mines
    { 66, "z402", 43, { 340.004f, -118.806f, 280.002f }, { 180.861f, -40.500f, -70.971f } }, // waughroon_shrine -> palborough_mines
    { 67, "z2s0", 59, { -119.065f, -65.707f, 280.921f }, { -110.465f, -2.083f, -54.469f } }, // west_ronfaure -> southern_san_doria
    { 67, "z2s2", 40, { -157.666f, -66.124f, 379.960f }, { -248.893f, 4.640f, 44.026f } }, // west_ronfaure -> northern_san_doria
    { 67, "z2s4", 18, { -11.697f, -53.643f, 140.000f }, { -16.472f, -54.180f, 140.003f } }, // west_ronfaure -> east_ronfaure
    { 67, "z2s6", 18, { 94.760f, -29.531f, -200.153f }, { 81.582f, -29.242f, -199.921f } }, // west_ronfaure -> east_ronfaure
    { 67, "z2s8", 22, { -740.570f, -68.478f, 623.341f }, { 100.002f, -2.062f, -38.021f } }, // west_ronfaure -> ghelsba_outpost
    { 67, "z2sa", 40, { -177.516f, -68.461f, 420.000f }, { -234.393f, -5.741f, 106.009f } }, // west_ronfaure -> northern_san_doria
    { 67, "z2sc", 31, { -560.415f, -10.328f, -613.176f }, { -559.978f, -3.098f, 680.592f } }, // west_ronfaure -> la_theine_plateau
    { 67, "z2se", 7, { -716.831f, -42.252f, 18.192f }, { -379.994f, -9.351f, -237.249f } }, // west_ronfaure -> bostaunieux_oubliette
    { 68, "z3h2", 29, { 680.278f, 12.371f, -100.201f }, { -519.361f, -31.872f, 340.020f } }, // western_altepa_desert -> korroloka_tunnel
    { 68, "z3h8", 30, { -19.832f, 12.931f, 443.826f }, { -20.008f, -22.161f, -242.030f } }, // western_altepa_desert -> kuftal_tunnel
    { 68, "z3ha", 51, { 179.942f, 14.684f, -285.087f }, { 179.993f, -9.754f, -147.950f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3hc", 51, { -739.979f, -13.356f, -765.012f }, { -740.014f, -17.602f, -521.835f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3he", 51, { -280.009f, 14.345f, 299.985f }, { -381.571f, -1.774f, 859.998f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3hg", 51, { -138.758f, 8.079f, -328.026f }, { 419.981f, -8.635f, -879.744f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3hi", 51, { -329.071f, 8.361f, -221.287f }, { -290.525f, -8.762f, -141.257f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3hk", 51, { 223.952f, 14.189f, 12.711f }, { 327.608f, -8.805f, 60.391f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3hm", 51, { -19.983f, 22.144f, 204.964f }, { -59.994f, -17.649f, 263.474f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3ho", 51, { -848.505f, 7.985f, -541.019f }, { -382.233f, -0.653f, -296.316f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3hq", 51, { -888.021f, 7.199f, -421.232f }, { -811.328f, -0.758f, -258.488f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3hs", 51, { -375.969f, 14.526f, 186.971f }, { -583.626f, -0.883f, 743.580f } }, // western_altepa_desert -> quicksand_caves
    { 68, "z3hu", 51, { -492.829f, 13.822f, 97.924f }, { -341.118f, -1.337f, 484.062f } }, // western_altepa_desert -> quicksand_caves
    { 69, "z340", 5, { 600.017f, -6.517f, -260.094f }, { -247.911f, -82.165f, 260.207f } }, // xarcabard -> beaucedine_glacier
    { 69, "z342", 10, { -437.021f, -52.941f, 20.018f }, { 412.020f, -13.611f, -19.964f } }, // xarcabard -> castle_zvahl_baileys
    { 69, "z344", 62, { -131.779f, -24.316f, 139.017f }, { -300.004f, -44.225f, -603.122f } }, // xarcabard -> uleguerand_range
    { 70, "z3y0", 20, { 273.019f, -43.500f, 150.416f }, { 219.949f, -86.032f, 19.489f } }, // yughott_grotto -> fort_ghelsba
    { 70, "z3y2", 20, { 291.230f, -27.265f, 249.336f }, { 226.688f, -46.417f, 101.045f } }, // yughott_grotto -> fort_ghelsba
    { 70, "z3y4", 20, { 50.504f, -15.840f, 70.595f }, { 6.587f, -22.088f, -107.077f } }, // yughott_grotto -> fort_ghelsba
    { 70, "z3y6", 22, { -251.344f, -3.365f, -69.672f }, { -2.049f, -2.202f, -60.185f } }, // yughott_grotto -> ghelsba_outpost
    { 70, "z3y8", 25, { 443.240f, -43.033f, 169.684f }, { -536.363f, 157.713f, -210.819f } }, // yughott_grotto -> horlais_peak
    { 70, "z3ya", 25, { 440.908f, -43.149f, 69.949f }, { 444.270f, -42.210f, 68.513f } }, // yughott_grotto -> horlais_peak
    { 71, "z4s0", 1, { 23.039f, -2.622f, 3.851f }, { -193.484f, -9.986f, -21.772f } }, // zeruhn_mines -> bastok_mines
    { 71, "z4s2", 29, { -273.927f, 12.872f, -20.256f }, { 459.967f, -41.728f, 160.627f } }, // zeruhn_mines -> korroloka_tunnel
};
