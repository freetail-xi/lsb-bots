#pragma once

// Hunt-help bring-in. No server types: tests/hunt_bring_test.cc compiles this header alone.

#include <cstdint>

namespace bots
{

enum class HuntBringStep : std::uint8_t
{
    Skip, // this helper was not invited; the scan keeps going
    Take, // the invite went out
};

// inviteChar false is this helper only. A stop there left every later helper out of the party.
inline auto huntBringStep(const bool sent) -> HuntBringStep
{
    return sent ? HuntBringStep::Take : HuntBringStep::Skip;
}

// help.brought has two slots. A third invite must not overwrite one.
inline auto huntBringFull(const std::uint32_t slot0, const std::uint32_t slot1) -> bool
{
    return slot0 != 0 && slot1 != 0;
}

} // namespace bots
