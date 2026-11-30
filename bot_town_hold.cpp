//
// Job ES owns the event night. Its eventGathering and eventAttends are the
// strong definitions. These weak ones are what town life calls until that
// file is linked, and they never hold a bot.
//

#include "common/cbasetypes.h"

namespace bots
{

__attribute__((weak, noinline)) auto eventGathering(uint8 /*cohort*/) -> bool
{
    return false;
}

__attribute__((weak, noinline)) auto eventAttends(uint32 /*charId*/, uint8 /*cohort*/) -> bool
{
    return false;
}

} // namespace bots
