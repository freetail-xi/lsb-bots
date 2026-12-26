#pragma once
//
// Pure movement rules for bot_move.cpp, testable without the server (tests/fastwalk_test.cc).
//

#include <algorithm>
#include <cstdint>

namespace bots::moverules
{

// FAST_WALK (owner 2026-12-17): a route walk in a zone with no real player runs at up to 2x player speed.
constexpr float kFastWalkScale = 2.0f;

// The extra factor on top of the player-speed scale. routeWalk is a route walk of the bot's own (not following a
// real player's party, not a deck wait); fighting covers an engaged bot and one with a battle target (pull, chase).
constexpr auto fastWalkFactor(const bool on, const bool routeWalk, const bool realInZone, const bool mounted, const bool fighting) -> float
{
    return on && routeWalk && !realInZone && !mounted && !fighting ? kFastWalkScale : 1.0f;
}

// A pathfinder speed times the factor, capped at 255 like BotPathOwner::scaled. A 1x factor returns it unchanged.
constexpr auto withFactor(const std::uint8_t speed, const float factor) -> std::uint8_t
{
    if (factor == 1.0f)
    {
        return speed;
    }
    return static_cast<std::uint8_t>(std::min(255.0f, static_cast<float>(speed) * factor));
}

} // namespace bots::moverules
