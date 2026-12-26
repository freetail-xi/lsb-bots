// PARTY_CAMP_ROAD_FIX (ROADPEN, Dec 21). The camp pick's road test (recruitRoadBlocked: every line toward the camp is
// penalised) read the LineStall row every walk feeds. A line's penalty is a planner preference (bot_stall.h: "a penalised
// only road is still taken"), but the camp pick treats any penalty as a closed road. 41.5.93: z324 (Rolanberry ->
// Sauromugue) was penalised all hour by farm and mission stalls (12 counted, last trips farm), and every party head-out
// from Rolanberry left out each camp behind it (428 "only road crosses a penalised zone line" lines). With the switch on,
// a second row per line counts only party-type walks' stalls (partylocal::partyTypeTrip's labels), and the camp pick
// reads that one. The planner's line order still uses the all-walk row. No server types: tests/roadpen_test.cc builds
// with -I. only.
#pragma once

#include "bot_stall.h"

#include <cstdint>
#include <string_view>

namespace bots::roadpen
{

// A stall on a walk with this label feeds the party road row (the labels partylocal::partyTypeTrip names: R46c "only
// party-type walks feed the camp pick").
inline constexpr auto partyRoadTrip(const std::string_view what) -> bool
{
    return what == "party" || what == "pfollow" || what == "follow" || what == "camp" || what == "recruit";
}

// The penalty the camp pick judges a line by. Off: the all-walk row, as before.
inline constexpr auto campLinePenalty(const bool fixOn, const float allWalks, const float partyWalks) -> float
{
    return fixOn ? partyWalks : allWalks;
}

// Which road tests read the party row. Round 2 (41.5.94: invite refusals "only road crosses a penalised zone line" rose
// from 6 to 46/h): the recruit/invite gate reads it too, not only the camp pick. Off: neither does.
// campPick: the camp pick (true) or the recruit/invite gate (false). Round 1 was fixOn && campPick.
inline constexpr auto partyRowJudges(const bool fixOn, [[maybe_unused]] const bool campPick) -> bool
{
    return fixOn;
}

// A stall on this walk also feeds the party row. Off: never (the row stays empty).
inline constexpr auto feedsPartyRow(const bool fixOn, const std::string_view what) -> bool
{
    return fixOn && partyRoadTrip(what);
}

// A crossing by this walk pays the party row back. Only the walks that feed it: a farm or solo bot crossing from beside
// the line says nothing about the road parties stall on. The row still clears by its own decay (30 min half-life).
inline constexpr auto paysPartyRow(const bool fixOn, const std::string_view what) -> bool
{
    return feedsPartyRow(fixOn, what);
}

// The "road kept" line: the old rule would have left the camp out, the party row does not. Said once per leader and zone
// per kKeptSayMs.
inline constexpr std::int64_t kKeptSayMs = 30LL * 60 * 1000;
inline constexpr auto keptSayDue(const std::int64_t lastMs, const std::int64_t nowMs) -> bool
{
    return lastMs == 0 || nowMs - lastMs >= kKeptSayMs;
}

} // namespace bots::roadpen
