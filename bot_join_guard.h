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

// Why a side holds or declines (the log line's words).
enum class JoinWhy : std::uint8_t
{
    None,
    Party,  // the bot is already in a party
    Row,    // a party row (with or without a gap)
    Zoning, // between zones, no row
    Left,   // S415 R13: the inviter left this map while this invite was held for it
    Away,   // S415 R14: the inviter is not on this map but has a party row or was here for this invite
};

struct JoinCheck
{
    JoinGuard step{ JoinGuard::Accept };
    bool      inviterSide{}; // whose row (or party) it is, for the log line
    JoinWhy   why{ JoinWhy::None };
};

// How long a gap may hold one invite before it is declined.
inline constexpr std::int64_t kJoinWaitMs = 10'000;

// self: the bot accepting a party invite. inviter: only when it is a character on this process (else
// inviterKnown false; the other map's handler checks its own side). waitedMs: how long this invite
// has been held so far. inviterHeld (S415 R13): this same invite was already held for the inviter's side
// (it was between zones here). An inviter that is now gone from this map is mid zone change into another
// process, where its row is back before its pointer: the hold goes on until maxWaitMs, it never accepts.
// inviterAway (S415 R14): the inviter is not on this map (inviterKnown false) and has a party row, or was on this map
// for this invite. It may be changing maps (its new map has the row before the pointer), so the accept waits until
// maxWaitMs and then goes ahead (Accept with why Away: the other map has had the time to put its party back). An
// inviter on another map with no row and never seen here is a genuine cross-map invite and is not delayed.
inline auto joinGuard(const JoinSide self, const bool inviterKnown, const JoinSide inviter, const std::int64_t waitedMs, const bool inviterHeld = false,
                      const bool inviterAway = false, const std::int64_t maxWaitMs = kJoinWaitMs) -> JoinCheck
{
    const auto held = [&](const bool inviterSide, const JoinWhy why) -> JoinCheck
    {
        return { waitedMs >= maxWaitMs ? JoinGuard::Skip : JoinGuard::Wait, inviterSide, why };
    };
    if (self.inParty)
    {
        return { JoinGuard::Skip, false, JoinWhy::Party };
    }
    if (self.row)
    {
        return self.gap ? held(false, JoinWhy::Row) : JoinCheck{ JoinGuard::Skip, false, JoinWhy::Row };
    }
    if (self.gap)
    {
        return held(false, JoinWhy::Zoning);
    }
    // An inviter with a party pointer is a plain AddMember (or nothing, when it does not lead).
    if (inviterKnown && !inviter.inParty)
    {
        if (inviter.row)
        {
            return inviter.gap ? held(true, JoinWhy::Row) : JoinCheck{ JoinGuard::Skip, true, JoinWhy::Row };
        }
        // Zoning with no row: the accept itself is fine, but the entity the server finds may be the old one.
        if (inviter.gap)
        {
            return held(true, JoinWhy::Zoning);
        }
    }
    if (!inviterKnown && inviterHeld)
    {
        return held(true, JoinWhy::Left);
    }
    if (!inviterKnown && inviterAway)
    {
        return { waitedMs >= maxWaitMs ? JoinGuard::Accept : JoinGuard::Wait, true, JoinWhy::Away };
    }
    return {};
}

// S415 R13: a hold's clock starts over only for a new invite: another inviter, or the invite went away
// (think drops the hold when it sees no invite). staleMs is a safety net far over the slowest think interval,
// so a slow think (AWAY_THINK_EVERY) or a skipped ask never restarts the 10 s.
inline auto joinHoldRestart(const bool haveHold, const bool sameInviter, const std::int64_t sinceAskMs, const std::int64_t staleMs) -> bool
{
    return !haveHold || !sameInviter || sinceAskMs > staleMs;
}

// The hold's safety net: a minute, or three think intervals when those are longer.
inline auto joinHoldStaleMs(const std::int64_t thinkMs) -> std::int64_t
{
    return thinkMs * 3 > 60'000 ? thinkMs * 3 : 60'000;
}

// "<who> <lead>, join held|skipped (<text>; ...)". A row or a party reads "already in a party"; a side that only
// changes zones reads "between zones" (S415 R13: it used to say "already in a party" there too).
inline constexpr auto joinGuardLead(const JoinCheck check) -> const char*
{
    return check.why == JoinWhy::Party || check.why == JoinWhy::Row ? "already in a party" : "between zones";
}

inline constexpr auto joinGuardText(const JoinCheck check) -> const char*
{
    switch (check.why)
    {
        case JoinWhy::None:
            return "accept";
        case JoinWhy::Party:
            return "own party";
        case JoinWhy::Row:
            if (check.inviterSide)
            {
                return check.step == JoinGuard::Wait ? "inviter's party row, inviter between zones" : "inviter has a party row";
            }
            return check.step == JoinGuard::Wait ? "own party row, between zones" : "own party row";
        case JoinWhy::Zoning:
            return check.inviterSide ? "inviter zoning" : "zoning";
        case JoinWhy::Left:
            return "inviter left this map between zones";
        case JoinWhy::Away:
            return "inviter not on this map with a party row or just left, waiting for its map";
    }
    return "accept";
}

// S415 R25 (bug fix, no switch): the inviter's side. A leader that zones re-saves its accounts_parties row (ReloadParty),
// and an invite it sent in that window is accepted against a null party pointer: the accept inserts the leader's row
// again ("Duplicate entry '274'": Mahvi homepointed, invited 1.1 s after the zone-in to Windurst Woods, zoned on 0.4 s
// later, the accept landed 34 ms after its next zone-in). So a leader sends no party invite while zoning or within
// kInviterSettleMs of a zone-in; the invite stays queued. sinceZoneInMs: since its last zone-in (negative: none known).
inline constexpr std::int64_t kInviterSettleMs = 3'000;

inline auto inviterHolds(const bool zoning, const std::int64_t sinceZoneInMs) -> bool
{
    return zoning || (sinceZoneInMs >= 0 && sinceZoneInMs < kInviterSettleMs);
}

// S415 R36 (bug fix, no switch): check first, as the server's own cross-map path does (ipc_client.cpp
// handleMessage_PartyInviteResponse SELECTs the invitee's row before AddMember(id)). The module never INSERTs into
// accounts_parties; CParty::AddMember does, and `new CParty(PInviter)` (inviter with no party pointer) inserts the
// inviter's row. Two accepts reach that insert with the inviter's row already there and no guard on it:
// - inviterRowAlone: the R14 "Away" accept after the 10 s wait (the inviter on another map). partyRows: the rows that
//   share the inviter's partyid (its own included; 0: it has no row). A row alone in its party is a party of one,
//   which the server never keeps (DisbandParty at one member): the other map has a stale row and no pointer, and the
//   accept would insert it again. A row with company is a live party (AddMember only) or one coming back (R14's wait).
//   S415 R36b: only for a pool-bot inviter (inviterBot). A real player's party with trusts only has exactly one
//   accounts_parties row (trustutils::SpawnTrust: new CParty(PMaster), trusts have no row) and is live; bots never
//   summon trusts, so a bot's lone row is the stale one.
inline auto inviterRowAlone(const int partyRows, const bool inviterBot) -> bool
{
    return inviterBot && partyRows == 1;
}

// - playerAcceptHeld: a real player's accept of a pool bot's party invite, the bot on this map. The R12 guard runs
//   only for bot accepts; a player's accept reaches the server unchecked. Held (the accept is not processed, the
//   player gets "cannot be processed" as the server's own refusals do) when the bot inviter has a row and no party
//   pointer: joinGuard's inviter side would not Accept. The bot invites again later.
//   S415 R36b: only when the inviter has a row (inviter.row). A bot zoning with no row (inviter.gap alone) makes
//   joinGuard Wait, but there is no row to insert twice: the accept goes through (the R25 Mahvi pattern).
inline auto playerAcceptHeld(const JoinSide inviter) -> bool
{
    return inviter.row && joinGuard(JoinSide{}, true, inviter, 0).step != JoinGuard::Accept;
}

} // namespace bots
