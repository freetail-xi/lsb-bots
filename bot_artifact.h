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

// WHM Messenger from Beyond, MNK Ghosts of the Past, RNG Sin Hunting.
// Within a quest the turn-in is before the fight, and the fight is before the pop,
// so a held drop is traded and a living NM is fought.
inline constexpr Step kSteps[] = {
    { 3, 0, 87, 0, -1, true, false, 0, 0, 0, 0, Mob::Any, 17723585u, 231, 128.838f, -10.999f, 128.338f, 689, 0, 0, false, Kind::Npc, "whm accept" },
    { 3, 0, 87, 1, -1, false, false, 1096, 0, 1096, 1, Mob::Any, 17723585u, 231, 128.838f, -10.999f, 128.338f, 690, 0, 0, true, Kind::Npc, "whm trade" },
    { 3, 0, 87, 1, -1, false, false, 0, 1096, 0, 0, Mob::Up, 17199566u, 103, -720.005f, -8.060f, 75.199f, 0, 0, 0, false, Kind::Nm, "marchelute" },
    { 3, 0, 87, 1, -1, false, false, 0, 1096, 0, 0, Mob::Down, 17199727u, 103, -715.882f, -10.750f, 65.982f, 0, 0, 1, false, Kind::Npc, "valkurm pop" },

    { 2, 1, 51, 0, -1, true, false, 0, 0, 0, 0, Mob::Any, 17743997u, 236, -160.604f, -7.480f, 3.141f, 231, 0, 0, false, Kind::Npc, "mnk accept" },
    { 2, 1, 51, 1, -1, false, false, 13122, 0, 13122, 1, Mob::Any, 17743997u, 236, -160.604f, -7.480f, 3.141f, 232, 0, 0, true, Kind::Npc, "mnk trade" },
    { 2, 1, 51, 1, -1, false, false, 0, 13122, 0, 0, Mob::Up, 17580337u, 196, -168.300f, -1.057f, 366.674f, 0, 0, 0, false, Kind::Nm, "wandering ghost" },
    { 2, 1, 51, 1, -1, false, false, 0, 13122, 605, 1, Mob::Down, 17580406u, 196, -177.553f, -0.418f, 371.719f, 0, 0, 1, false, Kind::Npc, "gusgen pickaxe" },

    { 11, 2, 72, 0, -1, true, true, 0, 0, 0, 0, Mob::Any, 17764470u, 241, 117.500f, -3.700f, 90.453f, 523, 0, 0, false, Kind::Npc, "rng accept" },
    { 11, 2, 72, 1, 0, false, false, 0, 0, 0, 0, Mob::Any, 17457359u, 166, -182.844f, 5.000f, -164.948f, 3, 0, 0, false, Kind::Npc, "rng perchond" },
    { 11, 2, 72, 1, 1, false, false, 0, 1107, 0, 0, Mob::Any, 0, 166, -182.844f, 5.000f, -164.948f, 0, 0, 0, false, Kind::Farm, "rng glittersand" },
    { 11, 2, 72, 1, 1, false, false, 1107, 0, 1107, 1, Mob::Any, 17457359u, 166, -182.844f, 5.000f, -164.948f, 5, 0, 0, false, Kind::Npc, "rng sand trade" },
    { 11, 2, 72, 1, 2, false, false, 0, 0, 0, 0, Mob::Any, 17203813u, 104, 99.912f, 5.396f, 385.975f, 10, 0, 0, false, Kind::Npc, "rng alexius" },
    { 11, 2, 72, 1, 3, false, false, 0, 0, 0, 0, Mob::Any, 17203872u, 104, -10.946f, -1.000f, 313.810f, 13, 0, 0, false, Kind::Npc, "rng qm" },
    { 11, 2, 72, 1, 4, false, false, 0, 0, 0, 0, Mob::Any, 17764470u, 241, 117.500f, -3.700f, 90.453f, 527, 0, 0, true, Kind::Npc, "rng finish" },
};

inline auto stepCount() -> std::size_t
{
    return sizeof(kSteps) / sizeof(kSteps[0]);
}

inline auto findStep(const Snap& snap) -> int
{
    return firstStep(kSteps, stepCount(), snap);
}

} // namespace bots::afq
