#pragma once

// AF1 step choice. No server types: the test compiles this on its own.
// The runner in bot_artifact.cpp walks the row this picks.

#include <cstddef>
#include <cstdint>

namespace bots::afq
{

inline constexpr uint16_t kFactBase = 6000;

enum class Kind : uint8_t
{
    Npc  = 1,
    Farm = 2,
    Nm   = 3,
};

enum class Mob : uint8_t
{
    Any  = 0,
    Up   = 1,
    Down = 2,
};

struct Step
{
    uint8_t     job;
    uint8_t     log;
    uint16_t    quest;
    uint8_t     status;    // 0 available, 1 accepted
    int16_t     prog;      // -1: ignore. Otherwise Quest[log][quest]Prog must equal this.
    bool        levelGate; // the accept row. An accepted quest does not check the level again.
    bool        advanced;  // the accept row also needs the job unlock bit
    uint16_t    needItem;  // at least one in the inventory
    uint16_t    lackItem;  // none in the inventory
    uint16_t    tradeItem; // the packet trades this. 0: a talk
    uint8_t     tradeQty;
    Mob         mob;
    uint32_t    npc;
    uint16_t    zone;
    float       x;
    float       y;
    float       z;
    uint16_t    csid;
    uint32_t    option;
    uint8_t     quiet;
    bool        reward; // the finish gives a weapon; one free slot
    Kind        kind;
    uint16_t    needKi;   // must hold this key item. 0: ignore
    uint16_t    lackKi;   // must not hold this key item. 0: ignore
    int16_t     killed;   // -1: ignore. With killedLt, Quest nmKilled must be below this; otherwise equal.
    bool        killedLt;
    uint8_t     day;      // 0: ignore. 1: the quest Timer is due (0, or today >= Timer)
    uint8_t     nmLevel;  // the NM this pop or group fight is judged on. 0: none
    uint32_t    ally;     // a second NM the fight also takes. 0: none
    float       stand;    // 0: the walker's usual stop. Else stand within this many yalms (Hide Flap is 1).
    bool        group;    // a QUEST_GROUPS fight. A party walks it only when every member is on this step.
    bool        prior;    // the accept row. Snap::prior must be set (Path of the Bard for the bard).
    const char* name;
};

struct Hold
{
    uint16_t item;
    uint32_t count;
};

struct Snap
{
    uint8_t  job;
    uint8_t  level;
    uint8_t  gate;
    bool     unlocked;
    uint8_t  status;
    int32_t  prog;
    bool     mobUp;
    Hold     hold[4]{};
    uint8_t  nHold{};
    uint16_t ki[6]{};
    uint8_t  nKi{};
    int32_t  killed{};   // Quest[log][quest]nmKilled. 0 when the quest has not set it.
    bool     dayDue{ true };
    bool     prior{};    // brd accept: hasCompletedQuest(JEUNO, PATH_OF_THE_BARD). Other rows do not read it.
};

inline auto held(const Snap& snap, const uint16_t item) -> uint32_t
{
    if (item == 0)
    {
        return 0;
    }
    for (uint8_t i = 0; i < snap.nHold; ++i)
    {
        if (snap.hold[i].item == item)
        {
            return snap.hold[i].count;
        }
    }
    return 0;
}

inline auto holdsKi(const Snap& snap, const uint16_t ki) -> bool
{
    if (ki == 0)
    {
        return false;
    }
    for (uint8_t i = 0; i < snap.nKi; ++i)
    {
        if (snap.ki[i] == ki)
        {
            return true;
        }
    }
    return false;
}

inline auto stepMatches(const Step& step, const Snap& snap) -> bool
{
    if (step.job != snap.job || step.status != snap.status)
    {
        return false;
    }
    if (step.prog >= 0 && static_cast<int32_t>(step.prog) != snap.prog)
    {
        return false;
    }
    if (step.levelGate)
    {
        if (snap.level < snap.gate)
        {
            return false;
        }
        if (step.advanced && !snap.unlocked)
        {
            return false;
        }
        if (step.prior && !snap.prior)
        {
            return false;
        }
    }
    if (step.needItem != 0 && held(snap, step.needItem) < 1)
    {
        return false;
    }
    if (step.lackItem != 0 && held(snap, step.lackItem) > 0)
    {
        return false;
    }
    if (step.mob == Mob::Up && !snap.mobUp)
    {
        return false;
    }
    if (step.mob == Mob::Down && snap.mobUp)
    {
        return false;
    }
    if (step.needKi != 0 && !holdsKi(snap, step.needKi))
    {
        return false;
    }
    if (step.lackKi != 0 && holdsKi(snap, step.lackKi))
    {
        return false;
    }
    if (step.killed >= 0)
    {
        if (step.killedLt)
        {
            if (snap.killed >= step.killed)
            {
                return false;
            }
        }
        else if (snap.killed != step.killed)
        {
            return false;
        }
    }
    if (step.day == 1 && !snap.dayDue)
    {
        return false;
    }
    return true;
}

// First matching row, or -1. Order in kSteps is the priority.
inline auto firstStep(const Step* rows, const std::size_t n, const Snap& snap) -> int
{
    if (rows == nullptr)
    {
        return -1;
    }
    for (std::size_t i = 0; i < n; ++i)
    {
        if (stepMatches(rows[i], snap))
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// Tail after kind, before the name: needKi, lackKi, killed, killedLt, day, nmLevel, ally, stand, group, prior.
// Within a quest the turn-in is before the fight, and the fight is before the pop,
// so a held drop is traded and a living NM is fought.
inline constexpr Step kSteps[] = {
    { 3, 0, 87, 0, -1, true, false, 0, 0, 0, 0, Mob::Any, 17723585u, 231, 128.838f, -10.999f, 128.338f, 689, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "whm accept" },
    { 3, 0, 87, 1, -1, false, false, 1096, 0, 1096, 1, Mob::Any, 17723585u, 231, 128.838f, -10.999f, 128.338f, 690, 0, 0, true, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "whm trade" },
    { 3, 0, 87, 1, -1, false, false, 0, 1096, 0, 0, Mob::Up, 17199566u, 103, -720.005f, -8.060f, 75.199f, 0, 0, 0, false, Kind::Nm, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "marchelute" },
    { 3, 0, 87, 1, -1, false, false, 0, 1096, 0, 0, Mob::Down, 17199727u, 103, -715.882f, -10.750f, 65.982f, 0, 0, 1, false, Kind::Npc, 0, 0, -1, false, 0, 41, 0, 0.f, false, false, "valkurm pop" },

    { 2, 1, 51, 0, -1, true, false, 0, 0, 0, 0, Mob::Any, 17743997u, 236, -160.604f, -7.480f, 3.141f, 231, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "mnk accept" },
    { 2, 1, 51, 1, -1, false, false, 13122, 0, 13122, 1, Mob::Any, 17743997u, 236, -160.604f, -7.480f, 3.141f, 232, 0, 0, true, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "mnk trade" },
    { 2, 1, 51, 1, -1, false, false, 0, 13122, 0, 0, Mob::Up, 17580337u, 196, -168.300f, -1.057f, 366.674f, 0, 0, 0, false, Kind::Nm, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "wandering ghost" },
    { 2, 1, 51, 1, -1, false, false, 0, 13122, 605, 1, Mob::Down, 17580406u, 196, -177.553f, -0.418f, 371.719f, 0, 0, 1, false, Kind::Npc, 0, 0, -1, false, 0, 45, 0, 0.f, false, false, "gusgen pickaxe" },

    { 11, 2, 72, 0, -1, true, true, 0, 0, 0, 0, Mob::Any, 17764470u, 241, 117.500f, -3.700f, 90.453f, 523, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "rng accept" },
    { 11, 2, 72, 1, 0, false, false, 0, 0, 0, 0, Mob::Any, 17457359u, 166, -182.844f, 5.000f, -164.948f, 3, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "rng perchond" },
    { 11, 2, 72, 1, 1, false, false, 0, 1107, 0, 0, Mob::Any, 0, 166, -182.844f, 5.000f, -164.948f, 0, 0, 0, false, Kind::Farm, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "rng glittersand" },
    { 11, 2, 72, 1, 1, false, false, 1107, 0, 1107, 1, Mob::Any, 17457359u, 166, -182.844f, 5.000f, -164.948f, 5, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "rng sand trade" },
    { 11, 2, 72, 1, 2, false, false, 0, 0, 0, 0, Mob::Any, 17203813u, 104, 99.912f, 5.396f, 385.975f, 10, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "rng alexius" },
    { 11, 2, 72, 1, 3, false, false, 0, 0, 0, 0, Mob::Any, 17203872u, 104, -10.946f, -1.000f, 313.810f, 13, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "rng qm" },
    { 11, 2, 72, 1, 4, false, false, 0, 0, 0, 0, Mob::Any, 17764470u, 241, 117.500f, -3.700f, 90.453f, 527, 0, 0, true, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "rng finish" },

    // BRD Painful Memory. Tros is lv 44. The bracelet is the key item the accept gives.
    { 10, 3, 63, 0, -1, true, true, 0, 0, 0, 0, Mob::Any, 17780764u, 245, -17.201f, -0.100f, -60.072f, 138, 1, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, true, "brd accept" },
    { 10, 3, 63, 1, 1, false, false, 0, 0, 0, 0, Mob::Any, 17457347u, 166, -287.717f, -45.002f, 211.928f, 8, 0, 0, true, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "brd finish" },
    { 10, 3, 63, 1, 0, false, false, 0, 0, 0, 0, Mob::Up, 17457309u, 166, -289.000f, -45.000f, 212.000f, 0, 0, 0, false, Kind::Nm, 228, 0, -1, false, 0, 44, 0, 0.f, true, false, "tros" },
    { 10, 3, 63, 1, 0, false, false, 0, 0, 0, 0, Mob::Down, 17457347u, 166, -287.717f, -45.002f, 211.928f, 0, 0, 1, false, Kind::Npc, 228, 0, -1, false, 0, 44, 0, 0.f, true, false, "tros pop" },

    // THF The Tenshodo Showdown. The stew is not sold and not a drop (steal only).
    { 6, 2, 69, 0, -1, true, false, 0, 0, 0, 0, Mob::Any, 17764466u, 241, 65.036f, -4.750f, 239.561f, 496, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "thf accept" },
    { 6, 2, 69, 1, 3, false, false, 0, 0, 0, 0, Mob::Any, 17780749u, 245, 45.560f, -0.099f, -19.555f, 10022, 0, 0, true, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "thf finish" },
    { 6, 2, 69, 1, 2, false, false, 0, 0, 4569, 1, Mob::Any, 17793032u, 248, 61.869f, -15.273f, 13.515f, 10004, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "thf stew" },
    { 6, 2, 69, 1, 1, false, false, 0, 0, 0, 0, Mob::Any, 17793032u, 248, 61.869f, -15.273f, 13.515f, 10002, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "thf elfriede" },
    { 6, 2, 69, 1, 0, false, false, 0, 0, 0, 0, Mob::Any, 17780749u, 245, 45.560f, -0.099f, -19.555f, 10021, 0, 0, false, Kind::Npc, 183, 0, -1, false, 0, 0, 0, 0.f, false, false, "thf harnek" },

    // WAR The Doorman. Gavotvut lv 45 and Barakbok lv 43 spawn together. The flap must be within 1 yalm.
    { 1, 1, 54, 0, -1, true, false, 0, 0, 0, 0, Mob::Any, 17735787u, 234, 75.120f, 0.f, -81.440f, 151, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "war accept" },
    { 1, 1, 54, 1, 2, false, false, 0, 0, 0, 0, Mob::Any, 17748013u, 237, 66.865f, -13.999f, -4.562f, 750, 0, 0, true, Kind::Npc, 209, 0, -1, false, 0, 0, 0, 0.f, false, false, "war naji" },
    { 1, 1, 54, 1, 1, false, false, 0, 0, 0, 0, Mob::Any, 17735787u, 234, 75.120f, 0.f, -81.440f, 153, 0, 0, false, Kind::Npc, 0, 0, -1, false, 1, 0, 0, 0.f, false, false, "war sword" },
    { 1, 1, 54, 1, 0, false, false, 0, 0, 0, 0, Mob::Any, 17735787u, 234, 75.120f, 0.f, -81.440f, 152, 0, 0, false, Kind::Npc, 208, 0, -1, false, 0, 0, 0, 0.f, false, false, "war grip" },
    { 1, 1, 54, 1, 0, false, false, 0, 0, 0, 0, Mob::Down, 17388024u, 149, 265.594f, 4.065f, -249.519f, 110, 0, 0, false, Kind::Npc, 0, 208, 3, false, 0, 0, 0, 0.9f, false, false, "war flap ki" },
    { 1, 1, 54, 1, 0, false, false, 0, 0, 0, 0, Mob::Up, 17387965u, 149, 293.542f, 3.519f, -216.794f, 0, 0, 0, false, Kind::Nm, 0, 208, 3, true, 0, 45, 17387966u, 0.f, true, false, "gavotvut" },
    { 1, 1, 54, 1, 0, false, false, 0, 0, 0, 0, Mob::Down, 17388024u, 149, 265.594f, 4.065f, -249.519f, 110, 0, 0, false, Kind::Npc, 0, 208, 3, true, 0, 45, 0, 0.9f, true, false, "war pop" },

    // DRK Dark Legacy. Vaa Huja is lv 45. The cherry is a HELM drop the item seeker already gathers.
    { 8, 1, 57, 0, -1, true, true, 0, 0, 0, 0, Mob::Any, 17748012u, 237, -26.263f, -10.000f, -3.596f, 751, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "drk accept" },
    { 8, 1, 57, 1, -1, false, false, 0, 0, 0, 0, Mob::Any, 17748012u, 237, -26.263f, -10.000f, -3.596f, 755, 0, 0, true, Kind::Npc, 235, 0, -1, false, 0, 0, 0, 0.f, false, false, "drk finish" },
    { 8, 1, 57, 1, 3, false, false, 0, 0, 0, 0, Mob::Any, 17371607u, 145, -61.200f, -3.726f, -448.098f, 0, 0, 1, false, Kind::Npc, 0, 235, -1, false, 0, 0, 0, 0.f, false, false, "drk formula" },
    { 8, 1, 57, 1, 2, false, false, 0, 0, 0, 0, Mob::Up, 17371579u, 145, -58.000f, -1.000f, -448.000f, 0, 0, 0, false, Kind::Nm, 0, 0, -1, false, 0, 45, 0, 0.f, true, false, "vaa huja" },
    { 8, 1, 57, 1, 2, false, false, 0, 0, 4445, 1, Mob::Down, 17371607u, 145, -61.200f, -3.726f, -448.098f, 0, 0, 1, false, Kind::Npc, 0, 0, -1, false, 0, 45, 0, 0.f, true, false, "drk cherry" },
    { 8, 1, 57, 1, 1, false, false, 0, 0, 0, 0, Mob::Any, 17752263u, 238, -50.897f, -6.250f, 110.772f, 697, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "drk cochal" },
    { 8, 1, 57, 1, 0, false, false, 0, 0, 0, 0, Mob::Any, 17748026u, 237, -45.206f, 2.777f, -32.202f, 752, 0, 0, false, Kind::Npc, 0, 0, -1, false, 0, 0, 0, 0.f, false, false, "drk letter" },
};

inline auto stepCount() -> std::size_t
{
    return sizeof(kSteps) / sizeof(kSteps[0]);
}

inline auto findStep(const Snap& snap) -> int
{
    return firstStep(kSteps, stepCount(), snap);
}

// The NM a pop step spawns, from nmLevel (the zone mobs.yaml). 0 for any other step. The pop is judged on this
// before the ??? is clicked or traded.
inline auto popNmLevel(const Step& step) -> int
{
    if (step.kind != Kind::Npc || step.mob != Mob::Down)
    {
        return 0;
    }
    return step.nmLevel;
}

// A pop, or a group fight, judged before the bot walks onto it. 0: the live mob's level decides, at the fight.
inline auto judgedLevel(const Step& step) -> int
{
    if (step.nmLevel == 0)
    {
        return 0;
    }
    if (step.kind == Kind::Npc && step.mob == Mob::Down)
    {
        return step.nmLevel;
    }
    if (step.group && step.kind == Kind::Nm)
    {
        return step.nmLevel;
    }
    return 0;
}

inline auto stepAt(const uint16_t fact) -> const Step*
{
    if (fact < kFactBase)
    {
        return nullptr;
    }
    const auto index = static_cast<std::size_t>(fact - kFactBase);
    if (index >= stepCount())
    {
        return nullptr;
    }
    return &kSteps[index];
}

// The fact every group step of this job shares, so a pop and its fight invite the same party.
inline auto gateFact(const uint8_t job) -> uint16_t
{
    for (std::size_t i = 0; i < stepCount(); ++i)
    {
        if (kSteps[i].job == job && kSteps[i].group)
        {
            return static_cast<uint16_t>(kFactBase + i);
        }
    }
    return 0xFFFF;
}

inline auto isAfGate(const uint16_t fact) -> bool
{
    return stepAt(fact) != nullptr;
}

// Same numbers as questgroup::bossSlack. Solo needs the NM's level + 2. A party of 2, or 3+ with no healer, may be
// 3 under. 3+ with a WHM, RDM or SCH may be 5 under.
inline auto fightSlack(const int size, const bool healer) -> int
{
    if (size <= 1)
    {
        return -2;
    }
    return size >= 3 && healer ? 5 : 3;
}

inline auto partyMayFight(const int size, const bool healer, const int minLevel, const int nmLevel) -> bool
{
    if (nmLevel <= 0 || size <= 0)
    {
        return false;
    }
    return minLevel + fightSlack(size, healer) >= nmLevel;
}

// QUEST_GROUPS fight gate: 3 bots, the lowest within 3 of the solo line (the NM's level + 2).
inline auto groupMayTake(const int members, const int minLevel, const int nmLevel) -> bool
{
    if (nmLevel <= 0)
    {
        return false;
    }
    const int need = nmLevel + 2;
    return members >= 3 && minLevel + 3 >= need;
}

// The 5/10/20/40-minute ladder for a refused step: fails is the count after this one (1..4).
inline auto ladderMinutes(const uint8_t fails) -> int
{
    constexpr int kWait[] = { 5, 10, 20, 40 };
    return kWait[fails == 0 ? 0 : (fails > 4 ? 3 : fails - 1)];
}

// Grok merge fix round (agy #12). One live clock (until, holdJob) and one parked one. waiting: this job may not start
// a step yet. retarget: point the live clock at job; another job's running wait is parked rather than overwritten, so a
// switch to a job with no quest (or a finished one) and back does not skip a 40-minute or death-guard wait.
template <typename T>
inline auto waiting(const uint8_t holdJob, const T until, const uint8_t parkJob, const T parkUntil, const uint8_t job, const T now) -> bool
{
    return (now < until && (holdJob == 0 || holdJob == job)) || (parkJob != 0 && parkJob == job && now < parkUntil);
}

template <typename T>
inline void retarget(uint8_t& holdJob, T& until, uint8_t& parkJob, T& parkUntil, const uint8_t job, const T now)
{
    if (holdJob == job)
    {
        return;
    }
    // The target's own parked wait comes back to the live clock; that frees the park slot.
    T next{};
    if (parkJob == job)
    {
        next      = now < parkUntil ? parkUntil : T{};
        parkJob   = 0;
        parkUntil = T{};
    }
    // The running wait being left is parked, unless a longer one for a third job already holds the slot.
    if (holdJob != 0 && now < until && !(parkJob != 0 && now < parkUntil && parkUntil > until))
    {
        parkJob   = holdJob;
        parkUntil = until;
    }
    until   = next;
    holdJob = job;
}

} // namespace bots::afq
