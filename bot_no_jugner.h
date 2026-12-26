// NO_JUGNER_PARTY_CAMPS (owner card Dec 21: "Let's kill Jugner as a party leveling spot."). Funguar and saplings in
// Jugner Forest wiped lv 21-27 bot parties every 2-3 h, also with their family capped at VT. With the switch on a bot
// party's camp pick leaves zone 104 out; the camp rows stay (solo, farm, presence solo floors and travel still use
// them). No server types, so tests/nojugner_test.cc compiles with -I. only.
#pragma once

#include <cstdint>

namespace bots::nojugner
{

inline constexpr uint16_t kJugnerForest = 104;

// A party camp pick (also a stored pin or a chained head-out) leaves this zone out.
inline constexpr auto skipsPartyCamp(const bool on, const uint16_t zone) -> bool
{
    return on && zone == kJugnerForest;
}

// A party may not open or keep a camp where it stands. realPlayer: one is with the party (real players first).
// ownTrip: a farm, mission or other trip that owns its stop.
inline constexpr auto refusesBotCamp(const bool on, const uint16_t zone, const bool realPlayer, const bool ownTrip) -> bool
{
    return skipsPartyCamp(on, zone) && !realPlayer && !ownTrip;
}

} // namespace bots::nojugner
