//
// QUEST_TRUSTS: which trusts to call, how many, and when a call is forbidden. No server types.
// The slot count is LandSandBoat's trust.lua rule (3, or 4 with Rhapsody in White, or 5 with Crimson),
// not a level curve. The server's canCast has no level curve either.
//

#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace bots::trustpick
{

enum class Role : std::uint8_t
{
    Other = 0,
    Healer,
    Tank,
};

enum class Deny : std::uint8_t
{
    None = 0,
    CastingOff,
    RealPlayer,
    Alliance,
    Zone,
    Battlefield,
    NotLeader,
    Seeking,
    Enmity,
    PartyDelay,
    NoRoom,
};

struct Known
{
    std::uint16_t spell{};
    Role          role{};
};

// Spell ids from the server spell list. A spell that is not here is Role::Other.
inline auto roleOf(const std::uint16_t spell) -> Role
{
    switch (spell)
    {
        case 898:  // Kupipi
        case 909:  // Mihli Aliapoh
        case 916:  // Cherukiki
        case 968:  // Adelheid
            return Role::Healer;
        case 897:  // Naji
        case 899:  // Excenmille
        case 902:  // Curilla
        case 903:  // Volker
        case 905:  // Trion
        case 910:  // Valaineral
        case 917:  // Iron Eater
            return Role::Tank;
        default:
            return Role::Other;
    }
}

inline auto nameOf(const std::uint16_t spell) -> const char*
{
    switch (spell)
    {
        case 896:
            return "Shantotto";
        case 897:
            return "Naji";
        case 898:
            return "Kupipi";
        case 899:
            return "Excenmille";
        case 900:
            return "Ayame";
        case 901:
            return "Nanaa Mihgo";
        case 902:
            return "Curilla";
        case 903:
            return "Volker";
        case 905:
            return "Trion";
        case 909:
            return "Mihli Aliapoh";
        case 910:
            return "Valaineral";
        case 912:
            return "Naja Salaheem";
        case 916:
            return "Cherukiki";
        case 917:
            return "Iron Eater";
        case 922:
            return "Lehko Habhoka";
        case 968:
            return "Adelheid";
        default:
            return nullptr;
    }
}

// Nation starter: Sandoria Excenmille, Bastok Naji, Windurst Kupipi.
inline auto starterSpell(const int nation) -> std::uint16_t
{
    if (nation == 0)
    {
        return 899;
    }
    if (nation == 1)
    {
        return 897;
    }
    if (nation == 2)
    {
        return 898;
    }
    return 0;
}

inline auto starterName(const int nation) -> const char*
{
    if (nation == 0)
    {
        return "Trust: San d'Oria";
    }
    if (nation == 1)
    {
        return "Trust: Bastok";
    }
    if (nation == 2)
    {
        return "Trust: Windurst";
    }
    return "Trust";
}

// 3 without the RoV key items, 4 with White, 5 with White and Crimson. Party size still caps the room.
inline auto trustCap(const bool white, const bool crimson) -> int
{
    if (white && crimson)
    {
        return 5;
    }
    if (white)
    {
        return 4;
    }
    return 3;
}

// Verified allowTrusts in the battlefield scripts. An unknown battlefield does not get a call.
inline auto battlefieldAllows(const std::uint16_t bcnmId, const std::uint16_t zone) -> bool
{
    if (bcnmId == 32 && zone == 140)
    {
        return true;
    }
    if ((bcnmId == 0 && zone == 139) || (bcnmId == 64 && zone == 144) || (bcnmId == 96 && zone == 146))
    {
        return true;
    }
    if ((bcnmId == 512 && zone == 206) || (bcnmId == 160 && zone == 165))
    {
        return true;
    }
    return false;
}

inline auto denied(const bool castingOn, const bool realPlayer, const bool alliance, const bool zoneAllows, const bool inBattlefield,
                   const bool battlefieldAllowsTrusts, const bool leader, const bool seeking, const bool enmity, const bool partyDelay, const int room) -> Deny
{
    if (!castingOn)
    {
        return Deny::CastingOff;
    }
    if (realPlayer)
    {
        return Deny::RealPlayer;
    }
    if (alliance)
    {
        return Deny::Alliance;
    }
    if (!zoneAllows)
    {
        return Deny::Zone;
    }
    if (inBattlefield && !battlefieldAllowsTrusts)
    {
        return Deny::Battlefield;
    }
    if (!leader)
    {
        return Deny::NotLeader;
    }
    if (seeking)
    {
        return Deny::Seeking;
    }
    if (enmity)
    {
        return Deny::Enmity;
    }
    if (partyDelay)
    {
        return Deny::PartyDelay;
    }
    if (room <= 0)
    {
        return Deny::NoRoom;
    }
    return Deny::None;
}

// Healer, then tank, then the rest. Duplicates are dropped. `cap` is trustCap minus trusts already out.
// `room` is party seats left under 6.
inline auto pick(const std::vector<Known>& known, const int cap, const int room) -> std::vector<std::uint16_t>
{
    if (cap <= 0 || room <= 0)
    {
        return {};
    }
    const int take = std::min(cap, room);
    std::vector<Known> rows = known;
    const auto rank = [](const Role role) -> int
    {
        if (role == Role::Healer)
        {
            return 0;
        }
        if (role == Role::Tank)
        {
            return 1;
        }
        return 2;
    };
    std::ranges::sort(rows, [&](const Known& a, const Known& b)
    {
        if (rank(a.role) != rank(b.role))
        {
            return rank(a.role) < rank(b.role);
        }
        return a.spell < b.spell;
    });
    std::vector<std::uint16_t> out;
    for (const auto& row : rows)
    {
        if (static_cast<int>(out.size()) >= take)
        {
            break;
        }
        bool seen = false;
        for (const auto id : out)
        {
            if (id == row.spell)
            {
                seen = true;
            }
        }
        if (!seen)
        {
            out.push_back(row.spell);
        }
    }
    return out;
}

} // namespace bots::trustpick
