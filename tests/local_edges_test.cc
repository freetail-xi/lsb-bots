// North Gustaberg's two levels, the early-stay words, and a party id of 0 on the fight counter.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/local_edges_test.cc -o /tmp/local_edges_test && /tmp/local_edges_test

#include "bot_party_local.h"

#include <iostream>
#include <string>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

} // namespace

int main()
{
    using namespace bots::partylocal;

    // A line leaves only from its own level. Other zones are not North Gustaberg, so every tag is usable.
    check(!ngLineOffLevel(0, "z2y6", false) && !ngLineOffLevel(104, "z2y4", true), "outside North Gustaberg a line is on level");
    check(!ngLineOffLevel(kNorthGustaberg, "z2y6", true) && !ngLineOffLevel(kNorthGustaberg, "z2y4", true), "the terrace lines leave from the terrace");
    check(ngLineOffLevel(kNorthGustaberg, "z2y6", false) && ngLineOffLevel(kNorthGustaberg, "z2y4", false), "the terrace lines do not leave from the lowland");
    check(ngLineOffLevel(kNorthGustaberg, "z2y0", true) && !ngLineOffLevel(kNorthGustaberg, "z2y0", false), "a lowland line leaves from the lowland only");
    check(!ngLineOffLevel(kNorthGustaberg, "", false) && ngLineOffLevel(kNorthGustaberg, "", true), "an empty tag is a lowland line");
    check(ngLineOffLevel(kNorthGustaberg, "z2y6 ", true) && !ngLineOffLevel(kNorthGustaberg, "z2y6 ", false),
          "a tag has to match exactly: a trailing space is a lowland line");

    // A zone-in records the landing. A login, and any other zone, does not: the position is judged later.
    check(!ngEntryTerraceAt(104, -500.0f, 40.0f, 0.0f, false).has_value(), "another zone records nothing");
    check(!ngEntryTerraceAt(kNorthGustaberg, -500.0f, 40.0f, 0.0f, true).has_value(), "a login records nothing");
    {
        const auto on = ngEntryTerraceAt(kNorthGustaberg, -500.0f, 40.0f, 0.0f, false);
        check(on.has_value() && *on, "a terrace landing inside the box is terrace");
    }
    {
        const auto low = ngEntryTerraceAt(kNorthGustaberg, -500.0f, 0.0f, 0.0f, false);
        check(low.has_value() && !*low, "lowland y is not terrace");
    }
    {
        const auto slope = ngEntryTerraceAt(kNorthGustaberg, -800.0f, 40.0f, 0.0f, false);
        check(slope.has_value() && !*slope, "terrace y outside the x box is not terrace");
    }
    {
        const auto lowCorner = ngEntryTerraceAt(kNorthGustaberg, kNgTerraceXMin, 25.0f, kNgTerraceZMin, false);
        const auto highCorner = ngEntryTerraceAt(kNorthGustaberg, kNgTerraceXMax, 70.0f, kNgTerraceZMax, false);
        check(lowCorner.has_value() && *lowCorner, "the low corner of the box, y 25, is terrace");
        check(highCorner.has_value() && *highCorner, "the high corner of the box, y 70, is terrace");
    }
    {
        const auto west = ngEntryTerraceAt(kNorthGustaberg, kNgTerraceXMin - 0.1f, 40.0f, 0.0f, false);
        const auto under = ngEntryTerraceAt(kNorthGustaberg, -500.0f, 24.9f, 0.0f, false);
        const auto over = ngEntryTerraceAt(kNorthGustaberg, -500.0f, 70.1f, 0.0f, false);
        check(west.has_value() && !*west, "just west of the box is not terrace");
        check(under.has_value() && !*under, "y under 25 is off the terrace");
        check(over.has_value() && !*over, "y over 70 is the upper plateau");
    }

    check(std::string(earlyStayText(EarlyStay::None)) == "", "no early stay: empty");
    check(std::string(earlyStayText(EarlyStay::NoCamp)) == "no camp", "no camp");
    check(std::string(earlyStayText(EarlyStay::LoopAvoid)) == "camp zone avoided (zone loop)", "zone loop");
    check(std::string(earlyStayText(EarlyStay::Rejected)) == "camp rejected for the level", "rejected");
    check(std::string(earlyStayText(EarlyStay::NoPlayer)) == "no player in the camp zone", "no player");
    check(std::string(earlyStayText(EarlyStay::PinRefused)) == "camp spot refused", "spot refused");

    // Party id 0 is not a party. A real id is counted once per window.
    {
        PartyFights tally;
        addParty(tally, 0);
        check(tally.minute.parties.empty() && tally.hour.parties.empty(), "party 0 is not counted");
        addParty(tally, 42);
        addParty(tally, 42);
        check(tally.minute.parties.size() == 1 && tally.hour.parties.count(42) == 1, "one party id, both windows, once");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
