// FAMILYDANGER (FAMILY_DANGER): the pure rules in bot_family_danger.h, checked against the 41.5.80 Shrieker wipes.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/familydanger_test.cc -o /tmp/familydanger_test && /tmp/familydanger_test

#include "bot_family_danger.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <vector>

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

using namespace bots;
using namespace bots::familydanger;

constexpr std::uint16_t kShrieker = 116;
constexpr std::uint16_t kLizard   = 174;
constexpr std::uint16_t kZoneCl   = 2; // Carpenters' Landing
constexpr std::int64_t  kT0       = 1'800'000'000;

// Owner card Dec 19 ("5+ party, all but one"): rows from the test server reports, then the edges.
void counts_()
{
    check(countsForFamily(5, 4), "counts: Lamhi Carpenters' Landing Shrieker, 4 of 5");
    check(countsForFamily(6, 5), "counts: Roropiri Carpenters' Landing Diving_Beetle, 5 of 6");
    check(countsForFamily(6, 5), "counts: Nellara Sauromugue Diving_Beetle, 5 of 6");
    check(countsForFamily(6, 5), "counts: Rauois Jugner Walking_Tree, 5 of 6");
    check(countsForFamily(5, 4), "counts: Aniyo Jugner Walking_Tree, 4 of 5");
    check(!countsForFamily(4, 3), "no: 3 of 4 (party under 5)");
    check(!countsForFamily(6, 4), "no: 4 of 6 (two left)");
    check(countsForFamily(6, 6), "counts: 6 of 6");
    check(countsForFamily(5, 5), "counts: 5 of 5");
    check(!countsForFamily(4, 4), "no: 4 of 4 (party under 5)");
}

void killer_()
{
    check(killerFamily({}) == 0, "killer: no deaths -> 0");
    check(killerFamily({ 0, 0 }) == 0, "killer: only unknown -> 0");
    check(killerFamily({ kShrieker, kLizard, kShrieker, 0 }) == kShrieker, "killer: most common family");
    check(killerFamily({ kShrieker, kLizard }) == kLizard, "killer: tie -> the latest");
}

void twoInTwo_()
{
    // Brisseau 19:20, Prosper 19:22 (two parties, 2 min apart): capped.
    std::vector<Wipe> wipes{ { kShrieker, kZoneCl, 101, kT0 }, { kShrieker, kZoneCl, 202, kT0 + 120 } };
    check(!capOf({ wipes[0] }, kShrieker, kT0 + 10).has_value(), "one wipe: not capped");
    const auto cap = capOf(wipes, kShrieker, kT0 + 130);
    check(cap.has_value(), "two parties' wipes in 8 h: capped");
    check(cap && cap->untilS == kT0 + 120 + kCapS, "cap: 6 h from the second wipe");
    check(cap && cap->zoneA == kZoneCl && cap->zoneB == kZoneCl, "cap: both wipes' zones");
    check(!capOf(wipes, kLizard, kT0 + 130).has_value(), "other family: not capped");
    check(!capOf(wipes, kShrieker, kT0 + 120 + kCapS).has_value(), "cap: lifted at 6 h");
    check(capOf(wipes, kShrieker, kT0 + 120 + kCapS - 1).has_value(), "cap: still on 1 s before 6 h");

    // Two wipes 8 h 1 s apart: no cap.
    std::vector<Wipe> far{ { kShrieker, kZoneCl, 101, kT0 }, { kShrieker, kZoneCl, 202, kT0 + kWindowS + 1 } };
    check(!capOf(far, kShrieker, kT0 + kWindowS + 2).has_value(), "two wipes over 8 h apart: not capped");
    std::vector<Wipe> edge{ { kShrieker, kZoneCl, 101, kT0 }, { kShrieker, kZoneCl, 202, kT0 + kWindowS } };
    check(capOf(edge, kShrieker, kT0 + kWindowS).has_value(), "two wipes exactly 8 h apart: capped");

    // Owner card Dec 20 ("Widen to 2 in 8 h"): a 3 h gap caps, a 9 h gap does not.
    check(kWindowS == 8LL * 60 * 60 && kKeepS == kWindowS + kCapS, "window 8 h, keep = window + cap");
    std::vector<Wipe> three{ { kShrieker, kZoneCl, 101, kT0 }, { kShrieker, kZoneCl, 202, kT0 + 3 * 3600 } };
    const auto capThree = capOf(three, kShrieker, kT0 + 3 * 3600 + 10);
    check(capThree && capThree->untilS == kT0 + 3 * 3600 + kCapS, "two wipes 3 h apart: capped for 6 h from the second");
    std::vector<Wipe> nine{ { kShrieker, kZoneCl, 101, kT0 }, { kShrieker, kZoneCl, 202, kT0 + 9 * 3600 } };
    check(!capOf(nine, kShrieker, kT0 + 9 * 3600 + 10).has_value(), "two wipes 9 h apart: not capped");

    // One wipe marked twice (watchWipe + the spread mark, 30 s apart, same party): one wipe.
    std::vector<Wipe> dupe{ { kShrieker, kZoneCl, 101, kT0 }, { kShrieker, kZoneCl, 101, kT0 + 30 } };
    check(!capOf(dupe, kShrieker, kT0 + 40).has_value(), "one wipe marked twice: not capped");
    // The same party wiping again 20 min later is a second wipe.
    std::vector<Wipe> again{ { kShrieker, kZoneCl, 101, kT0 }, { kShrieker, kZoneCl, 101, kT0 + 1200 } };
    check(capOf(again, kShrieker, kT0 + 1300).has_value(), "same party, two wipes 20 min apart: capped");

    // A third wipe inside the cap renews it.
    wipes.push_back({ kShrieker, 5, 303, kT0 + 3600 });
    const auto renewed = capOf(wipes, kShrieker, kT0 + 3700);
    check(renewed && renewed->untilS == kT0 + 3600 + kCapS && renewed->zoneB == 5, "third wipe within 8 h of the second: renews");

    // A future row (clock skew between processes) is not counted yet.
    std::vector<Wipe> ahead{ { kShrieker, kZoneCl, 101, kT0 }, { kShrieker, kZoneCl, 202, kT0 + 500 } };
    check(!capOf(ahead, kShrieker, kT0 + 100).has_value(), "a wipe after now: not counted yet");
    check(!capOf(ahead, 0, kT0 + 600).has_value(), "family 0: never capped");
}

void con_()
{
    check(conRefused(true, SoloCon::IncrediblyTough), "capped: IT refused");
    check(!conRefused(true, SoloCon::VeryTough), "capped: VT allowed");
    check(!conRefused(true, SoloCon::Tough), "capped: Tough allowed");
    check(!conRefused(false, SoloCon::IncrediblyTough), "not capped: IT allowed");
}

void book_()
{
    Book b;
    b.wipes.push_back({ kShrieker, kZoneCl, 101, kT0 });
    auto ch = update(b, kT0 + 10);
    check(ch.capped.empty() && ch.lifted.empty(), "book: one wipe, no change");
    b.wipes.push_back({ kShrieker, kZoneCl, 202, kT0 + 120 });
    ch = update(b, kT0 + 130);
    check(ch.capped.size() == 1 && ch.capped[0].first == kShrieker, "book: second wipe -> newly capped");
    check(capped(b, kShrieker) && !capped(b, kLizard), "book: capped() per family");
    ch = update(b, kT0 + 200);
    check(ch.capped.empty() && ch.lifted.empty(), "book: still capped, no new change");
    ch = update(b, kT0 + 120 + kCapS);
    check(ch.lifted.size() == 1 && ch.lifted[0] == kShrieker && !capped(b, kShrieker), "book: lifted at 6 h");
    update(b, kT0 + kKeepS + 121);
    check(b.wipes.empty(), "book: rows past 14 h (window + cap) pruned");

    // The table read keeps this process's own rows the read missed, and takes the others'.
    Book m;
    m.wipes.push_back({ kShrieker, kZoneCl, 101, kT0 });
    mergeRead(m, { { kShrieker, 7, 202, kT0 + 60 } });
    check(m.wipes.size() == 2, "merge: own row kept, other process's row added");
    mergeRead(m, { { kShrieker, kZoneCl, 101, kT0 }, { kShrieker, 7, 202, kT0 + 60 } });
    check(m.wipes.size() == 2, "merge: no duplicates");
    check(update(m, kT0 + 70).capped.size() == 1, "merge: two processes' wipes cap the family");
}

void names_()
{
    const auto a = parseFamilyLine("    FUNGUAR            = 116,");
    check(a && a->first == 116 && a->second == "funguar", "parse: FUNGUAR = 116");
    const auto b = parseFamilyLine("    SEA_MONK = 245,");
    check(b && b->first == 245 && b->second == "sea monk", "parse: SEA_MONK -> sea monk");
    check(!parseFamilyLine("xi.mobFamily =").has_value(), "parse: header line refused");
    check(!parseFamilyLine("-- GENERATED from data/ecosystems.yaml. Do not edit.").has_value(), "parse: comment refused");
    std::map<std::uint16_t, std::string> names{ { 116, "funguar" } };
    check(familyLabel(names, 116) == "funguar" && familyLabel(names, 9) == "#9", "label: name or #id");
    check(cappedLine("funguar", "Carpenters_Landing", "Carpenters_Landing") ==
              "bots: family funguar capped at VT for 6 h (2 wipes in 8 h: Carpenters_Landing, Carpenters_Landing)",
          "log: capped line");
    check(liftedLine("funguar") == "bots: family funguar cap lifted", "log: lifted line");
}

void census_()
{
    Census c;
    censusSwitch(c, true, kT0);
    check(!censusDue(c, kT0 + 10), "census: not due at start");
    c.refused.insert(5);
    c.refused.insert(5);
    c.refused.insert(6);
    std::map<std::uint16_t, Cap> caps{ { 116, Cap{ kT0, kT0 + 3600, 2, 2 } } };
    check(censusText(c, caps, { { 116, "funguar" } }, kT0) ==
              "bots: familydanger hour: capped families 1 (funguar 60 min left), pulls refused by the family cap 2",
          "census: line");
    check(censusText(Census{}, {}, {}, kT0) == "bots: familydanger hour: capped families 0, pulls refused by the family cap 0", "census: empty line");
    check(censusDue(c, kT0 + kCensusS), "census: due after an hour");
    censusReset(c, kT0 + kCensusS);
    check(c.refused.empty() && c.on, "census: reset keeps on");
}

// FAMCAP (41.5.91): the 6 funguar (143) rows of bot_family_wipes and the other families' rows, as the table read returns
// them; the .91 process was ready at 01:37:01, its first puller look came about 40 min later (as on .89: ready 18:59:52,
// first census 20:40:29), and the evidence was taken at 02:59:21. Times in seconds from 12/20 00:00.
constexpr std::uint16_t kFunguar = 143;
constexpr std::int64_t  kDay     = 1'797'000'000; // any midnight stands in for 12/20 00:00

constexpr auto at(const int h, const int m, const int s) -> std::int64_t
{
    return kDay + h * 3600LL + m * 60LL + s;
}

auto tableRows() -> std::vector<Wipe>
{
    return {
        { 143, 2, 764, at(17, 47, 17) },   { 144, 110, 841, at(17, 53, 48) }, { 143, 104, 585, at(18, 7, 36) },  { 5, 103, 780, at(18, 44, 7) },
        { 81, 184, 140, at(20, 16, 15) },  { 10, 126, 642, at(20, 20, 43) },  { 143, 104, 126, at(20, 26, 5) },  { 182, 2, 317, at(20, 57, 24) },
        { 103, 184, 259, at(21, 12, 7) },  { 152, 104, 399, at(21, 18, 12) }, { 178, 196, 317, at(21, 46, 18) }, { 126, 103, 748, at(22, 11, 36) },
        { 143, 196, 206, at(22, 48, 35) }, { 182, 2, 892, at(23, 19, 48) },   { 143, 196, 206, at(23, 48, 24) }, { 143, 104, 810, at(26, 27, 6) },
    };
}

auto has(const std::vector<std::string>& lines, const std::string& prefix) -> bool
{
    return std::ranges::any_of(lines, [&](const std::string& l) { return l.starts_with(prefix); });
}

void famcap_()
{
    const std::map<std::uint16_t, std::string> names{ { kFunguar, "funguar" } };
    const auto                                  rows = tableRows();
    const auto readAll = [&](const std::int64_t now) -> std::optional<std::vector<Wipe>>
    {
        std::vector<Wipe> out;
        for (const auto& w : rows)
        {
            if (w.atS >= now - kKeepS && w.atS <= now)
            {
                out.push_back(w);
            }
        }
        return out;
    };
    const auto capAt = capOf(rows, kFunguar, at(26, 59, 21));
    check(capAt.has_value() && capAt->untilS == at(26, 27, 6) + kCapS, "famcap: the table caps funguar at 02:59 (until 08:27)");

    // .91: ready 01:37:01, looks every minute from 02:17 to 02:59.
    {
        Book                     b;
        Census                   c;
        std::vector<std::string> lines;
        const auto               boot = at(25, 37, 1);
        for (auto now = at(26, 17, 0); now <= at(26, 59, 21); now += 60)
        {
            auto out = look(b, c, true, now, boot, readAll, names);
            lines.insert(lines.end(), out.begin(), out.end());
        }
        check(capped(b, kFunguar), "famcap .91: the read caps funguar");
        check(has(lines, "bots: family funguar capped at VT (from the table, "), "famcap .91: the capped line once at the first read");
        check(std::ranges::count_if(lines, [](const std::string& l) { return l.starts_with("bots: family funguar capped"); }) == 1,
              "famcap .91: the capped line only once");
        check(has(lines, "bots: familydanger hour: capped families 2 (funguar "), "famcap .91: the census prints an hour after boot");
    }
    // .90: ready 00:07:43, first look ~00:48, restarted 01:37:01.
    {
        Book                     b;
        Census                   c;
        std::vector<std::string> lines;
        for (auto now = at(24, 48, 0); now <= at(25, 37, 0); now += 60)
        {
            auto out = look(b, c, true, now, at(24, 7, 43), readAll, names);
            lines.insert(lines.end(), out.begin(), out.end());
        }
        check(has(lines, "bots: familydanger hour: capped families 2 (funguar "), "famcap .90: the census prints before the restart");
    }
    // The exact from-table line.
    {
        Book       b;
        Census     c;
        const auto out = look(b, c, true, at(26, 27, 6), at(25, 37, 1), readAll, names);
        check(!out.empty() && out[0] == "bots: family funguar capped at VT (from the table, 360 min left)", "famcap: from-table line text");
    }
    // Off: nothing is read or printed, and the census only notes the switch.
    {
        Book       b;
        Census     c;
        bool       read = false;
        const auto out  = look(b, c, false, at(26, 0, 0), at(25, 0, 0),
                               [&](std::int64_t) -> std::optional<std::vector<Wipe>>
                               {
                                   read = true;
                                   return std::nullopt;
                               },
                               names);
        check(out.empty() && !read && b.caps.empty() && !c.on && c.startS == 0, "famcap off: no read, no line, no census clock");
    }
    // Switched on mid-run (not the first look of the process): the hour starts at switch-on, as before.
    {
        Book   b;
        Census c;
        (void)look(b, c, false, at(25, 0, 0), at(24, 0, 0), readAll, names);
        const auto first = look(b, c, true, at(25, 30, 0), at(24, 0, 0), readAll, names);
        check(!has(first, "bots: familydanger hour:"), "famcap: switch-on mid-run prints no census at once");
        const auto early = look(b, c, true, at(26, 29, 0), at(24, 0, 0), readAll, names);
        check(!has(early, "bots: familydanger hour:"), "famcap: switch-on mid-run: none inside the hour");
        check(c.on && c.startS == at(25, 30, 0), "famcap: switch-on mid-run starts the census hour then");
        const auto due = look(b, c, true, at(26, 30, 0), at(24, 0, 0), readAll, names);
        check(has(due, "bots: familydanger hour:"), "famcap: switch-on mid-run: the census an hour later");
    }
    // A cap booked by this process's own wipe line is not logged again from the table.
    {
        Book b;
        b.loggedCap.insert(kFunguar);
        Census     c;
        const auto out = look(b, c, true, at(26, 30, 0), at(25, 37, 1), readAll, names);
        check(!has(out, "bots: family funguar capped"), "famcap: own capped line is not repeated");
    }
    // A failed first read logs nothing; the next good read logs the cap.
    {
        Book       b;
        Census     c;
        const auto fail = [](std::int64_t) -> std::optional<std::vector<Wipe>> { return std::nullopt; };
        const auto out1 = look(b, c, true, at(26, 30, 0), at(25, 37, 1), fail, names);
        const auto out2 = look(b, c, true, at(26, 31, 0), at(25, 37, 1), readAll, names);
        check(!has(out1, "bots: family funguar capped") && has(out2, "bots: family funguar capped at VT (from the table, "),
              "famcap: a failed read waits for the first good one");
    }
}

} // namespace

int main()
{
    famcap_();
    counts_();
    killer_();
    twoInTwo_();
    con_();
    book_();
    names_();
    census_();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
