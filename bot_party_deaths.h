#pragma once

// S415 R36 (PARTY_LOCAL_FIRST). The party's death memory, kept outside the Pull. No server types:
// tests/party_deaths_test.cc compiles this header alone.
//
// Root cause (JOB_S415_R36_NOTES.md): the wipe watch (bot_pull.cpp watchWipe) lives on the Pull and counts only deaths
// inside 3 minutes. A small party whose members die one after another (the healer dry, then the rest over a minute or
// more) homepoints after 60 s each; the leader in town drops the Pull (dropCampIfLeft) and its death map with it, and
// deaths spread past 3 minutes are pruned anyway. Mamhi's party died to Tiny_Lycopodium three times in 9 minutes with
// no wipe line and walked straight back to the same mob each time. Here every death is noted when it happens:
// - Family: kFamilyDeaths deaths of the party within kDeathWindowMs in one zone to one mob family mark that zone and
//   family unsafe for the party kFamilyUnsafeMs (every later death to it renews the mark); the party's pulls and field
//   hunts skip that family there.
// - Spread wipe: the distinct members dead in one zone within kDeathWindowMs, judged with the wipe rule
//   (pullcap::isWipe on the party size): a wipe spread over minutes marks the zone as watchWipe does.

#include "bot_pull_cap.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <vector>

namespace bots::partydeath
{

inline constexpr std::int64_t kDeathWindowMs  = 15 * 60 * 1000;
inline constexpr int          kFamilyDeaths   = 2;
inline constexpr std::int64_t kFamilyUnsafeMs = 30 * 60 * 1000;

struct Death
{
    std::uint32_t party{};  // the leader's id at the death
    std::uint32_t member{};
    std::uint16_t zone{};
    std::uint16_t family{}; // the killer's mob family (0: unknown)
    std::int64_t  at{};
    std::optional<std::array<float, 3>> pos{}; // CAMP_HOT_WIDER: where it lay (x, y, z), set by the caller
};

struct FamilyMark
{
    std::uint32_t party{};
    std::uint16_t zone{};
    std::uint16_t family{};
    std::int64_t  until{};
};

struct Book
{
    std::vector<Death>      deaths;
    std::vector<FamilyMark> marks;
};

struct Noted
{
    int  familyDeaths{}; // this party's deaths to this family in this zone within the window (this one included)
    bool familyMarked{}; // the family mark is new (false: none, or an existing mark renewed)
    bool familyRenewed{};
    int  zoneDead{};     // distinct members of this party dead in this zone within the window
    bool spreadWipe{};   // this death made it a wipe (the first time inside the window)
};

inline void prune(Book& book, const std::int64_t now)
{
    std::erase_if(book.deaths, [&](const Death& d) { return now - d.at > kDeathWindowMs; });
    std::erase_if(book.marks, [&](const FamilyMark& m) { return m.until <= now; });
}

inline auto distinctDead(const Book& book, const std::uint32_t party, const std::uint16_t zone) -> int
{
    std::set<std::uint32_t> ids;
    for (const auto& d : book.deaths)
    {
        if (d.party == party && d.zone == zone)
        {
            ids.insert(d.member);
        }
    }
    return static_cast<int>(ids.size());
}

// One death. partySize: the party's characters (the wipe rule's involved). Prunes first; a death is one row per
// call (the caller notes each death once).
inline auto noteDeath(Book& book, const std::uint32_t party, const std::uint32_t member, const std::uint16_t zone, const std::uint16_t family,
                      const int partySize, const std::int64_t now) -> Noted
{
    prune(book, now);
    Noted out;
    const bool memberAlready = std::ranges::any_of(book.deaths, [&](const Death& d) { return d.party == party && d.zone == zone && d.member == member; });
    const int  deadBefore    = distinctDead(book, party, zone);
    book.deaths.push_back(Death{ party, member, zone, family, now, {} });
    out.zoneDead   = memberAlready ? deadBefore : deadBefore + 1;
    out.spreadWipe = !memberAlready && pullcap::isWipe(partySize, out.zoneDead) && !pullcap::isWipe(partySize, deadBefore);
    if (family == 0)
    {
        return out;
    }
    out.familyDeaths = static_cast<int>(
        std::ranges::count_if(book.deaths, [&](const Death& d) { return d.party == party && d.zone == zone && d.family == family; }));
    if (out.familyDeaths < kFamilyDeaths)
    {
        return out;
    }
    const auto mark = std::ranges::find_if(book.marks, [&](const FamilyMark& m) { return m.party == party && m.zone == zone && m.family == family; });
    if (mark != book.marks.end())
    {
        mark->until       = std::max(mark->until, now + kFamilyUnsafeMs);
        out.familyRenewed = true;
        return out;
    }
    book.marks.push_back(FamilyMark{ party, zone, family, now + kFamilyUnsafeMs });
    out.familyMarked = true;
    return out;
}

// S415 R36b: one wipe, one mark. The spread wipe marks and logs only when the camp's 3-min watch (watchWipe,
// Pull::wiped) has not already marked this wipe; otherwise the hour report counts it twice and the second mark
// rewrites the carried level. watchMarked: the leader's Pull in this zone has `wiped` set.
inline auto spreadWipeMarks(const Noted& noted, const bool watchMarked) -> bool
{
    return noted.spreadWipe && !watchMarked;
}

// The families this party may not pull or hunt in this zone now (usually empty).
inline auto unsafeFamilies(const Book& book, const std::uint32_t party, const std::uint16_t zone, const std::int64_t now) -> std::vector<std::uint16_t>
{
    std::vector<std::uint16_t> out;
    for (const auto& m : book.marks)
    {
        if (m.party == party && m.zone == zone && m.until > now)
        {
            out.push_back(m.family);
        }
    }
    return out;
}

// ms left on this party's mark for this zone and family (0: none).
inline auto familyUnsafeLeft(const Book& book, const std::uint32_t party, const std::uint16_t zone, const std::uint16_t family, const std::int64_t now)
    -> std::int64_t
{
    std::int64_t left = 0;
    for (const auto& m : book.marks)
    {
        if (m.party == party && m.zone == zone && m.family == family && m.until > now)
        {
            left = std::max(left, m.until - now);
        }
    }
    return left;
}

inline auto book() -> Book&
{
    static Book rows;
    return rows;
}

} // namespace bots::partydeath
