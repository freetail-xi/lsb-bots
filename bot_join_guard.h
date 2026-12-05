//
// S415 R12 (bug fix, no switch): a bot accepting a party invite must not make the server insert an
// accounts_parties row that is already there (charid is the primary key).
// The 0x074 accept runs `new CParty(PInviter)` when the inviter has no party pointer (that inserts the
// inviter's row) and then AddMember(invitee) (the invitee's row). A leader who already leads a party
// and is between zones (the old entity is gone, ReloadParty has not put PParty back yet) has a row
// and a null pointer, so a member's late accept re-inserts the leader: "Duplicate entry 'N'".
// No server types: tests/join_guard_test.cc compiles this header alone.
//

#pragma once

#include <cstdint>

namespace bots
{

// One side of the accept (the bot accepting, or its inviter) as the module sees it now.
// row: an accounts_parties row is still there after releaseStaleParty had its chance.
// gap: zoning, or the short window after a zone-in in which ReloadParty may not have run yet.
struct JoinSide
{
    bool inParty{}; // PParty set
    bool row{};
    bool gap{};
};

enum class JoinGuard : std::uint8_t
{
    Accept,
    Wait, // a gap: the row is real and the pointer comes back; the invite stays and think asks again
    Skip, // a row with no party (or the invitee already in one): decline, the insert would fail
};

struct JoinCheck
{
    JoinGuard step{ JoinGuard::Accept };
    bool      inviterSide{}; // whose row (or party) it is, for the log line
};

// How long a gap may hold one invite before it is declined.
inline constexpr std::int64_t kJoinWaitMs = 10'000;

// self: the bot accepting a party invite. inviter: only when it is a character on this process (else
// inviterKnown false; the other map's handler checks its own side). waitedMs: how long this invite
// has been held so far.
inline auto joinGuard(const JoinSide self, const bool inviterKnown, const JoinSide inviter, const std::int64_t waitedMs, const std::int64_t maxWaitMs = kJoinWaitMs)
    -> JoinCheck
{
    const auto held = [&](const bool inviterSide) -> JoinCheck
    {
        return { waitedMs >= maxWaitMs ? JoinGuard::Skip : JoinGuard::Wait, inviterSide };
    };
    if (self.inParty)
    {
        return { JoinGuard::Skip, false };
    }
    if (self.row)
    {
        return self.gap ? held(false) : JoinCheck{ JoinGuard::Skip, false };
    }
    if (self.gap)
    {
        return held(false);
    }
    // An inviter with a party pointer is a plain AddMember (or nothing, when it does not lead).
    if (inviterKnown && !inviter.inParty)
    {
        if (inviter.row)
        {
            return inviter.gap ? held(true) : JoinCheck{ JoinGuard::Skip, true };
        }
        // Zoning with no row: the accept itself is fine, but the entity the server finds may be the old one.
        if (inviter.gap)
        {
            return held(true);
        }
    }
    return {};
}

inline constexpr auto joinGuardText(const JoinCheck check) -> const char*
{
    if (check.step == JoinGuard::Accept)
    {
        return "accept";
    }
    if (check.inviterSide)
    {
        return check.step == JoinGuard::Wait ? "inviter between zones" : "inviter has a party row";
    }
    return check.step == JoinGuard::Wait ? "between zones" : "own party row";
}

} // namespace bots
