// One table of job-unlock steps. The runner in bot_mission.cpp walks the first row whose
// quest state matches, the same way a mission chain walks kFacts. Reading the quest log
// and char vars is fine. The rows do not write them: the NPC scripts do, from the packets.
#pragma once

#include "bot_mission_data.h"

namespace bots::ju
{

constexpr uint16_t kLevelAdv = 255; // main.ADVANCED_JOB_LEVEL
constexpr uint8_t  kNoPre    = 255;
constexpr uint8_t  kAnyState = 255;

constexpr uint16_t kNight     = 1;   // Vanadiel 21:30 through 05:40
constexpr uint16_t kTimerWait = 2;   // char var is a unix time; not ready while it is still ahead
constexpr uint16_t kTimerLive = 4;   // ready only while that time is still ahead
constexpr uint16_t kTimerDone = 8;   // ready once that time has passed and is not zero
constexpr uint16_t kBitOff    = 16;  // (var & arg) == 0
constexpr uint16_t kBitOn     = 32;  // (var & arg) != 0
constexpr uint16_t kKills     = 64;  // equip item0 and fight until the char var reaches arg
constexpr uint16_t kSaber     = 128; // Old Sabertooth must die to its poison. Do not strike it
constexpr uint16_t kRainbow   = 256; // a zone-in whose weather element is still missing
constexpr uint16_t kLeech     = 512; // Korroloka Leeches: one spawn, one kill, the key item
constexpr uint16_t kUpdate    = 1024; // 0x05B update before the event end
constexpr uint16_t kWin       = 2048; // battlefield win option (a wyvern name)

struct Step
{
    uint8_t     job;
    uint8_t     log;
    uint8_t     quest;
    uint8_t     status; // 0 available, 1 accepted, 2 completed, 255 ignore
    const char* var;
    int16_t     varEq; // -1 ignore
    int16_t     varLt;
    int16_t     varGe;
    uint16_t    needKi;
    uint16_t    lackKi;
    uint16_t    needKi2;
    uint8_t     level;
    uint8_t     preLog;
    uint8_t     preQuest;
    ms::Kind    kind;
    uint16_t    zone;
    uint32_t    npc;
    float       x;
    float       y;
    float       z;
    uint16_t    csid;
    uint32_t    option;
    uint16_t    item0;
    uint8_t     n0;
    uint16_t    item1;
    uint8_t     n1;
    uint16_t    hold;     // must be in the bag; not traded
    uint16_t    lackItem; // this step is over once the bag has it
    uint8_t     quiet;
    uint16_t    flags;
    uint32_t    arg; // a kill count, a bit, or a mob id
    const char* name;
    const char* also; // a second char var. Bit flags read this when it is set. -1 alsoEq ignores it
    int16_t     alsoEq;
};

constexpr Step make(uint8_t job, uint8_t log, uint8_t quest, uint8_t status, const char* var, int16_t varEq, int16_t varLt, int16_t varGe, uint16_t needKi,
                    uint16_t lackKi, uint16_t needKi2, uint8_t level, uint8_t preLog, uint8_t preQuest, ms::Kind kind, uint16_t zone, uint32_t npc, float x,
                    float y, float z, uint16_t csid, uint32_t option, uint16_t item0, uint8_t n0, uint16_t item1, uint8_t n1, uint16_t hold, uint16_t lackItem,
                    uint8_t quiet, uint16_t flags, uint32_t arg, const char* name, const char* also = nullptr, int16_t alsoEq = -1)
{
    return Step{ job, log, quest, status, var, varEq, varLt, varGe, needKi, lackKi, needKi2, level, preLog, preQuest, kind, zone, npc, x, y, z, csid,
                 option, item0, n0, item1, n1, hold, lackItem, quiet, flags, arg, name, also, alsoEq };
}

// Talk. varEq -1 ignores the char var. level 255 is the advanced-job level.
constexpr Step talk(uint8_t job, uint8_t log, uint8_t quest, uint8_t status, const char* var, int16_t varEq, uint8_t level, uint8_t preLog, uint8_t preQuest,
                    uint16_t zone, uint32_t npc, float x, float y, float z, uint16_t cs, uint32_t opt, uint16_t flags, const char* name)
{
    return make(job, log, quest, status, var, varEq, -1, -1, 0, 0, 0, level, preLog, preQuest, ms::Kind::Npc, zone, npc, x, y, z, cs, opt, 0, 0, 0, 0, 0, 0, 0,
                flags, 0, name);
}

constexpr Step talkGe(uint8_t job, uint8_t log, uint8_t quest, uint8_t status, const char* var, int16_t varGe, uint8_t level, uint16_t zone, uint32_t npc,
                      float x, float y, float z, uint16_t cs, const char* name)
{
    return make(job, log, quest, status, var, -1, -1, varGe, 0, 0, 0, level, kNoPre, 0, ms::Kind::Npc, zone, npc, x, y, z, cs, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, name);
}

inline constexpr Step kSteps[] = {
    // Paladin. A Squire's Test, A Squire's Test II, then A Knight's Test.
    talk(7, 0, 10, 0, "Quest[0][10]Option", 0, 0, kNoPre, 0, 230, 17719359u, -138.332f, -10.800f, 65.760f, 616, 0, 0, "squire accept"),
    talk(7, 0, 10, 0, "Quest[0][10]Option", 1, 0, kNoPre, 0, 230, 17719359u, -138.332f, -10.800f, 65.760f, 631, 0, 0, "squire accept again"),
    make(7, 0, 10, 1, nullptr, -1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 230, 17719359u, -138.332f, -10.800f, 65.760f, 617, 0, 940, 1, 0, 0, 0, 0, 0, 0, 0,
         "squire root"),
    talk(7, 0, 19, 0, nullptr, -1, 10, 0, 10, 230, 17719359u, -138.332f, -10.800f, 65.760f, 625, 0, 0, "squire ii accept"),
    make(7, 0, 19, 1, nullptr, -1, -1, -1, 0, 141, 0, 0, kNoPre, 0, ms::Kind::Npc, 193, 17568172u, -91.745f, 1.246f, 276.166f, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0,
         "squire pool"),
    make(7, 0, 19, 1, "Quest[0][19]Timer", -1, -1, -1, 0, 141, 0, 0, kNoPre, 0, ms::Kind::Npc, 193, 17568173u, -140.279f, 0.736f, 265.654f, 0, 0, 0, 0, 0, 0, 0, 0, 1,
         kTimerLive, 0, "squire dew"),
    make(7, 0, 19, 1, nullptr, -1, -1, -1, 141, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 230, 17719359u, -138.332f, -10.800f, 65.760f, 626, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "squire ii done"),
    talk(7, 0, 29, 0, "Quest[0][29]Option", 0, kLevelAdv, 0, 19, 230, 17719359u, -138.332f, -10.800f, 65.760f, 627, 0, 0, "knight accept"),
    talk(7, 0, 29, 0, "Quest[0][29]Option", 1, kLevelAdv, 0, 19, 230, 17719359u, -138.332f, -10.800f, 65.760f, 635, 0, 0, "knight accept again"),
    make(7, 0, 29, 1, nullptr, -1, -1, -1, 0, 144, 0, 0, kNoPre, 0, ms::Kind::Npc, 230, 17719300u, 55.749f, -8.601f, -29.354f, 633, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "book of the east"),
    make(7, 0, 29, 1, nullptr, -1, -1, -1, 0, 145, 0, 0, kNoPre, 0, ms::Kind::Npc, 230, 17719301u, -55.749f, -8.601f, -29.252f, 634, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "book of the west"),
    make(7, 0, 29, 1, nullptr, -1, -1, -1, 144, 146, 145, 0, kNoPre, 0, ms::Kind::Npc, 149, 17388011u, -221.597f, 2.799f, -295.391f, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0,
         "knight well"),
    make(7, 0, 29, 1, nullptr, -1, -1, -1, 146, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 230, 17719359u, -138.332f, -10.800f, 65.760f, 628, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "knight unlock"),

    // Dark Knight. Blade of Darkness. Chaosbringer, then 100 kills, then Beadeaux.
    talk(8, 1, 28, 0, nullptr, -1, kLevelAdv, kNoPre, 0, 234, 17735684u, 53.532f, -0.051f, -37.149f, 99, 0, 0, "darkness accept"),
    make(8, 1, 28, 1, "Quest[1][28]Prog", 0, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::ZoneIn, 172, 0, -78.366f, 0.000f, 21.864f, 130, 0, 0, 0, 0, 0, 0, 16607, 0, 0, 0,
         "chaosbringer"),
    make(8, 1, 28, 1, "Quest[1][28]Prog", -1, -1, 1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::ZoneIn, 172, 0, -78.366f, 0.000f, 21.864f, 131, 0, 0, 0, 0, 0, 0, 16607, 0, 0, 0,
         "chaosbringer again"),
    make(8, 1, 28, 1, "ChaosbringerKills", -1, 100, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Nm, 107, 0, -143.148f, 12.816f, -34.349f, 0, 0, 16607, 1, 0, 0, 16607, 0, 0,
         kKills, 100, "chaosbringer kills"),
    make(8, 1, 28, 1, "ChaosbringerKills", -1, -1, 100, 0, 0, 0, 0, kNoPre, 0, ms::Kind::ZoneIn, 147, 0, -356.000f, 0.999f, 56.000f, 121, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "dark knight unlock"),

    // Beastmaster. Chocobo's Wounds, Save My Son, then one cutscene.
    talk(9, 3, 4, 0, nullptr, -1, 20, kNoPre, 0, 244, 17776652u, -57.023f, 8.199f, 97.519f, 71, 1, 0, "wounds accept"),
    make(9, 3, 4, 1, "Quest[3][4]Prog", 1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 244, 17776650u, -61.257f, 8.199f, 92.925f, 57, 0, 534, 1, 0, 0, 0, 0, 0,
         kTimerWait, 0, "wounds feed 1", "Quest[3][4]Timer"),
    make(9, 3, 4, 1, "Quest[3][4]Prog", 2, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 244, 17776650u, -61.257f, 8.199f, 92.925f, 58, 0, 534, 1, 0, 0, 0, 0, 0,
         kTimerWait, 0, "wounds feed 2", "Quest[3][4]Timer"),
    make(9, 3, 4, 1, "Quest[3][4]Prog", 3, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 244, 17776650u, -61.257f, 8.199f, 92.925f, 99, 0, 534, 1, 0, 0, 0, 0, 0,
         kTimerWait, 0, "wounds feed 3", "Quest[3][4]Timer"),
    make(9, 3, 4, 1, "Quest[3][4]Prog", 4, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 244, 17776650u, -61.257f, 8.199f, 92.925f, 59, 0, 534, 1, 0, 0, 0, 0, 0,
         kTimerWait, 0, "wounds feed 4", "Quest[3][4]Timer"),
    make(9, 3, 4, 1, "Quest[3][4]Prog", 5, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 244, 17776650u, -61.257f, 8.199f, 92.925f, 60, 0, 534, 1, 0, 0, 0, 0, 0,
         kTimerWait, 0, "wounds feed 5", "Quest[3][4]Timer"),
    make(9, 3, 4, 1, "Quest[3][4]Prog", 6, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 244, 17776650u, -61.257f, 8.199f, 92.925f, 64, 0, 534, 1, 0, 0, 0, 0, 0,
         kTimerWait, 0, "wounds done", "Quest[3][4]Timer"),
    talk(9, 3, 5, 0, nullptr, -1, kLevelAdv, 3, 4, 245, 17780840u, -82.220f, -7.650f, -168.839f, 164, 0, 0, "save my son accept"),
    make(9, 3, 5, 1, "Quest[3][5]Prog", 0, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 126, 17293708u, -264.775f, -3.718f, 28.767f, 0, 0, 0, 0, 0, 0, 0, 0, 0, kNight, 0,
         "nightflowers"),
    make(9, 3, 5, 1, "Quest[3][5]Prog", 1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 245, 17780840u, -82.220f, -7.650f, -168.839f, 163, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "save my son done"),
    talk(9, 3, 19, 0, nullptr, -1, kLevelAdv, 3, 5, 244, 17776652u, -57.023f, 8.199f, 97.519f, 70, 0, 0, "beastmaster unlock"),

    // Bard. The Old Monument, A Minstrel in Despair, then the Valkurm song runes.
    talk(10, 3, 11, 0, "Quest[3][11]Prog", 0, kLevelAdv, kNoPre, 0, 245, 17780764u, -17.201f, -0.100f, -60.072f, 102, 0, 0, "monument accept"),
    make(10, 3, 11, 0, "Quest[3][11]Prog", 1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 118, 17261137u, -246.144f, 15.999f, -279.381f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "monument runes"),
    make(10, 3, 11, 0, "Quest[3][11]Prog", 2, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 118, 17261137u, -246.144f, 15.999f, -279.381f, 2, 0, 917, 1, 0, 0, 0, 0, 0, 0, 0,
         "monument parchment"),
    make(10, 3, 12, 0, nullptr, -1, -1, -1, 0, 0, 0, 0, 3, 11, ms::Kind::Npc, 118, 17261137u, -246.144f, 15.999f, -279.381f, 2, 0, 917, 1, 0, 0, 0, 634, 0, 0, 0,
         "minstrel parchment"),
    make(10, 3, 12, 0, nullptr, -1, -1, -1, 0, 0, 0, 0, 3, 11, ms::Kind::Npc, 245, 17780764u, -17.201f, -0.100f, -60.072f, 101, 0, 634, 1, 0, 0, 0, 0, 0, 0, 0,
         "minstrel done"),
    talk(10, 3, 20, 0, nullptr, -1, 0, 3, 12, 103, 17199695u, -717.633f, -7.574f, 102.987f, 2, 0, 0, "bard unlock"),

    // Ranger. The Fanged One. The tiger has to die of the poison the spawn puts on it.
    talk(11, 2, 31, 0, nullptr, -1, kLevelAdv, kNoPre, 0, 241, 17764470u, 117.500f, -3.700f, 90.453f, 351, 0, 0, "fanged accept"),
    make(11, 2, 31, 1, "Quest[2][31]Prog", 0, -1, -1, 0, 117, 0, 0, kNoPre, 0, ms::Kind::Npc, 120, 17269227u, 665.245f, -8.736f, -380.112f, 0, 0, 0, 0, 0, 0, 0, 0, 1,
         kSaber, 17268808u, "old sabertooth"),
    make(11, 2, 31, 1, "Quest[2][31]Timer", -1, -1, -1, 0, 117, 0, 0, kNoPre, 0, ms::Kind::Npc, 120, 17269227u, 665.245f, -8.736f, -380.112f, 0, 0, 0, 0, 0, 0, 0, 0, 1,
         kTimerLive, 0, "tiger fang"),
    make(11, 2, 31, 1, nullptr, -1, -1, -1, 117, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 241, 17764470u, 117.500f, -3.700f, 90.453f, 357, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "ranger unlock"),

    // Samurai. Forge Your Destiny.
    talk(12, 5, 129, 0, nullptr, -1, kLevelAdv, kNoPre, 0, 252, 17809424u, 90.348f, -7.086f, -5.913f, 25, 1, 0, "forge accept"),
    make(12, 5, 129, 1, "Quest[5][129]Option", -1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 252, 17809427u, 6.266f, -0.308f, -4.719f, 44, 0, 0, 0, 0, 0, 0, 1151, 0,
         kBitOff, 1, "oriental steel", "Quest[5][129]waitTime", 0),
    make(12, 5, 129, 1, "Quest[5][129]Option", -1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 252, 17809421u, 16.439f, 0.096f, 25.704f, 40, 0, 0, 0, 0, 0, 0, 1198, 0,
         kBitOff, 2, "sacred sprig", "Quest[5][129]waitTime", 0),
    make(12, 5, 129, 1, "Quest[5][129]Prog", 0, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 121, 17273394u, 642.317f, -4.877f, -149.643f, 0, 0, 1021, 1, 0, 0, 1198, 0, 1, 0,
         0, "spawn treant"),
    make(12, 5, 129, 1, "Quest[5][129]Prog", 0, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Nm, 121, 17272838u, 642.317f, -4.877f, -149.643f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "guardian treant"),
    make(12, 5, 129, 1, "Quest[5][129]Prog", 1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 121, 17273394u, 642.317f, -4.877f, -149.643f, 0, 0, 1198, 1, 0, 0, 0, 1153, 1, 0,
         0, "sacred branch"),
    make(12, 5, 129, 1, "Quest[5][129]waitTime", 0, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 108, 17220158u, -709.195f, 2.681f, 102.290f, 0, 0, 1151, 1, 0, 0, 0, 1152, 1,
         0, 0, "spawn forger"),
    make(12, 5, 129, 1, nullptr, -1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Nm, 108, 17219999u, -710.000f, 2.000f, 102.000f, 0, 0, 0, 0, 0, 0, 0, 1152, 0, 0, 0,
         "forger"),
    make(12, 5, 129, 1, "Quest[5][129]Option", -1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 252, 17809427u, 6.266f, -0.308f, -4.719f, 47, 0, 645, 1, 0, 0, 0, 1151, 0,
         kBitOn, 1, "oriental steel again", "Quest[5][129]waitTime", 0),
    make(12, 5, 129, 1, "Quest[5][129]Option", -1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 252, 17809421u, 16.439f, 0.096f, 25.704f, 43, 0, 737, 2, 738, 1, 0, 1198, 0,
         kBitOn, 2, "sprig again", "Quest[5][129]Prog", 0),
    make(12, 5, 129, 1, "Quest[5][129]waitTime", 0, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 252, 17809424u, 90.348f, -7.086f, -5.913f, 27, 0, 1152, 1, 1153, 1, 0, 0, 0, 0,
         0, "forge the sword"),
    make(12, 5, 129, 1, "Quest[5][129]waitTime", -1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 252, 17809424u, 90.348f, -7.086f, -5.913f, 29, 0, 0, 0, 0, 0, 0, 0, 0,
         kTimerDone, 0, "samurai unlock"),

    // Ninja. Ayame and Kaede.
    talk(13, 1, 60, 0, nullptr, -1, kLevelAdv, kNoPre, 0, 236, 17743910u, 48.350f, -6.872f, 69.181f, 240, 0, 0, "ayame accept"),
    make(13, 1, 60, 1, "Quest[1][60]Prog", 0, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 236, 17743879u, -94.579f, -2.299f, 30.463f, 241, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "kagetora"),
    make(13, 1, 60, 1, "Quest[1][60]Prog", 1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 236, 17743909u, 31.966f, -6.771f, 68.784f, 242, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "ensetsu"),
    make(13, 1, 60, 1, "Quest[1][60]Prog", 2, -1, -1, 0, 257, 0, 0, kNoPre, 0, ms::Kind::Npc, 173, 17486242u, -206.819f, -9.909f, 176.239f, 0, 0, 0, 0, 0, 0, 0, 0, 1, kLeech,
         17486187u, "korroloka leeches"),
    make(13, 1, 60, 1, "Quest[1][60]Prog", 3, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 236, 17743909u, 31.966f, -6.771f, 68.784f, 245, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "coral turned in"),
    make(13, 1, 60, 1, "Quest[1][60]Prog", 4, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 252, 17809466u, -26.276f, 0.530f, -8.323f, 95, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "ryoma"),
    make(13, 1, 60, 1, "Quest[1][60]Prog", 5, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 236, 17743909u, 31.966f, -6.771f, 68.784f, 246, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "ninja unlock"),

    // Dragoon. The Holy Crest, then the Ghelsba battlefield. Win option 1 names the wyvern.
    make(14, 0, 93, 0, "TheHolyCrest_Event", 0, -1, -1, 0, 0, 0, kLevelAdv, kNoPre, 0, ms::Kind::Npc, 232, 17727559u, -0.841f, -8.000f, -122.787f, 24, 0, 0, 0, 0, 0, 0, 0, 0,
         0, 0, "crest rumor"),
    make(14, 0, 93, 0, "TheHolyCrest_Event", 1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 167, 17461511u, 30.431f, -24.019f, 19.843f, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "novalmauge"),
    make(14, 0, 93, 0, "TheHolyCrest_Event", 2, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 231, 17723419u, 98.609f, 0.000f, 114.141f, 65, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "crest accepted"),
    make(14, 0, 93, 1, "TheHolyCrest_Event", 3, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 198, 17588780u, 210.835f, -0.593f, -100.224f, 0, 0, 605, 1, 0, 0, 0, 1159, 1, 0,
         0, "wyvern egg"),
    make(14, 0, 93, 1, "TheHolyCrest_Event", 3, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 231, 17723419u, 98.609f, 0.000f, 114.141f, 62, 0, 0, 0, 0, 0, 1159, 0, 0, 0, 0,
         "egg to morjean"),
    make(14, 0, 93, 1, "TheHolyCrest_Event", 4, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 119, 17265243u, 640.026f, -15.911f, 10.705f, 56, 0, 1159, 1, 0, 0, 0, 0, 0, 0, 0,
         "egg buried"),
    make(14, 0, 93, 1, "TheHolyCrest_Event", 5, -1, -1, 0, 294, 0, 0, kNoPre, 0, ms::Kind::Npc, 233, 17731592u, -30.953f, 0.000f, -8.386f, 60, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         "dragon curse remedy"),
    make(14, 0, 93, 1, nullptr, -1, -1, -1, 294, 0, 0, 0, kNoPre, 0, ms::Kind::Bcnm, 140, 17350951u, -165.357f, -11.672f, 77.771f, 32001, 1, 0, 0, 0, 0, 0, 0, 0, kWin, 1,
         "holy crest"),

    // Summoner. I Can Hear a Rainbow. The ruby is bought, crafted, or farmed. It is not granted.
    make(15, 2, 75, 0, nullptr, -1, -1, -1, 0, 0, 0, kLevelAdv, kNoPre, 0, ms::Kind::Npc, 239, 17756175u, -26.000f, -14.498f, 262.994f, 384, 0, 0, 0, 0, 0, 1125, 0, 0, 0, 0,
         "rainbow accept"),
    make(15, 2, 75, 1, "Quest[2][75]Prog", 0, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::ZoneIn, 100, 0, -349.000f, -16.000f, -223.000f, 51, 0, 0, 0, 0, 0, 1125, 0, 0, kRainbow | kUpdate,
         0, "rainbow light"),
    make(15, 2, 75, 1, "Quest[2][75]Prog", 1, -1, -1, 0, 0, 0, 0, kNoPre, 0, ms::Kind::Npc, 102, 17195653u, -179.693f, 8.845f, 254.327f, 124, 0, 1125, 1, 0, 0, 0, 0, 0, 0, 0,
         "summoner unlock"),
};

// A zone-in that can record one rainbow light, and the cutscene that zone plays.
struct Rainbow
{
    uint16_t zone;
    uint16_t csid;
    float    x;
    float    y;
    float    z;
};

inline constexpr Rainbow kRainbows[] = {
    { 100, 51, -349.000f, -16.000f, -223.000f },  { 101, 21, 664.231f, -11.849f, -539.413f },
    { 106, 244, 671.000f, -1.000f, 347.000f },     { 107, 901, -143.148f, 12.816f, -34.349f },
    { 115, 48, 135.000f, 0.000f, -305.000f },      { 116, 50, 258.263f, -17.175f, -442.665f },
    { 102, 123, 345.677f, 24.101f, -31.757f },     { 108, 104, 141.024f, 24.178f, 248.831f },
    { 117, 35, 102.632f, 40.039f, 315.188f },      { 103, 3, -157.143f, 3.500f, -129.677f },
    { 118, 3, -246.144f, 15.999f, -279.381f },     { 104, 15, -73.420f, 2.196f, 100.557f },
    { 105, 901, 320.578f, 7.500f, 81.109f },       { 109, 13, 626.120f, 24.999f, -464.700f },
    { 110, 2, -686.216f, -31.556f, -369.723f },    { 119, 31, 450.741f, 2.110f, -290.736f },
    { 120, 3, 203.939f, 0.000f, -238.811f },       { 111, 114, 401.270f, 0.000f, 279.150f },
    { 112, 9, -424.150f, -44.110f, -14.610f },     { 123, 11, -249.000f, 0.000f, 517.000f },
    { 124, 2, 546.093f, 0.134f, -432.901f },       { 121, 2, -324.360f, 0.115f, 474.307f },
    { 114, 2, -61.942f, 3.949f, 224.900f },        { 125, 2, -659.294f, 0.237f, -338.234f },
    { 113, 2, -156.929f, -7.999f, 198.128f },
};

} // namespace bots::ju

// The Old Lady and Elder Memories. One character does one of them. The rows do not write the quest:
// Vera's and Isacio's scripts do, from the talk and the trade. Prog -1 is the accept.
namespace bots::sq
{

constexpr uint8_t  kLog      = 4;
constexpr uint8_t  kOldLady  = 10; // otherAreas.THE_OLD_LADY
constexpr uint8_t  kElder    = 24; // otherAreas.ELDER_MEMORIES
constexpr uint8_t  kAvailable = 0;
constexpr uint8_t  kAccepted  = 1;
constexpr int16_t  kAccept    = -1;
constexpr uint16_t kBuburimu  = 118;
constexpr uint16_t kValkurm   = 103;

struct Row
{
    uint8_t     which; // 0 The Old Lady, 1 Elder Memories
    uint8_t     status;
    int16_t     prog;
    uint16_t    zone;
    uint32_t    npc;
    float       x;
    float       y;
    float       z;
    uint16_t    csid;
    uint32_t    option;
    uint16_t    item; // 0 on the accept. One of these is traded, never granted
    uint16_t    zonePrefer; // farm this zone when a drop is loaded there
    const char* name;
};

inline constexpr Row kSteps[] = {
    // The Old Lady. Vera, Mhaura. Option 40 accepts. Prog 0, 1, 2 are the three trades. CS 137 calls unlockJob(0).
    { 0, kAvailable, kAccept, 249, 17797156u, -53.022f, -3.913f, 17.223f, 131, 40, 0, 0, "The Old Lady" },
    { 0, kAccepted, 0, 249, 17797156u, -53.022f, -3.913f, 17.223f, 135, 0, 542, kBuburimu, "The Old Lady" },
    { 0, kAccepted, 1, 249, 17797156u, -53.022f, -3.913f, 17.223f, 136, 0, 541, kBuburimu, "The Old Lady" },
    { 0, kAccepted, 2, 249, 17797156u, -53.022f, -3.913f, 17.223f, 137, 0, 540, kBuburimu, "The Old Lady" },
    // Elder Memories. Isacio, Selbina. Same shape. CS 117 calls unlockJob(0).
    { 1, kAvailable, kAccept, 248, 17793058u, -58.083f, -0.894f, -46.438f, 111, 40, 0, 0, "Elder Memories" },
    { 1, kAccepted, 0, 248, 17793058u, -58.083f, -0.894f, -46.438f, 115, 0, 538, kValkurm, "Elder Memories" },
    { 1, kAccepted, 1, 248, 17793058u, -58.083f, -0.894f, -46.438f, 116, 0, 537, kValkurm, "Elder Memories" },
    { 1, kAccepted, 2, 248, 17793058u, -58.083f, -0.894f, -46.438f, 117, 0, 539, kValkurm, "Elder Memories" },
};

} // namespace bots::sq
