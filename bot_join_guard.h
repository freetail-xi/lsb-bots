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
#include <vector>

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
    bool offMap{}; // PARTY_ZONE_INVITE_FIX: this process has its character, but it is mid zone change and the server cannot find it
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

// PARTY_ZONE_INVITE_FIX: JoinSide::offMap for the inviter. found: the server's own lookup (GetCharFromWorld, by id and the
// invite's targid) has it, so the accept is handled at once, on this process. A real player's invite is never held here.
inline auto inviterOffMap(const bool fixOn, const bool inviterBot, const bool zoning, const bool found) -> bool
{
    return fixOn && inviterBot && zoning && !found;
}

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
    // PARTY_ZONE_INVITE_FIX: the old character keeps its party pointer until the zone-in destroys it, but it is off the
    // zone lists. The accept cannot find it there, goes out through the world server and comes back after the zone-in,
    // when the new character has no pointer yet: new CParty(inviter) inserts the inviter's row again.
    if (inviterKnown && inviter.inParty && inviter.offMap)
    {
        return held(true, JoinWhy::Zoning);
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

// S415 R40 (bug fix, no switch): the inviter's side BEFORE the zone-out. Voth (445) invited a far member 3.5 s before
// zoning (walking to z310, 1.5 s before snapping to its stand); the accept came back across processes during the
// hand-off, PParty was null, and `new CParty(PInviter)` inserted the leader's row again ("Duplicate entry '445'",
// 41.5.22). So a leader also sends no party invite while its route's current hop is a zone line within
// kInviteLineNear (flat), or within kInviteSnapMs of snapping a stand to a zone line. The invite stays queued.
// Bounded: the line hold ends when neither holds (moved away), and after kInviteLineHoldMaxMs on the same line (a
// leader standing at a line invites again). A clock not seen for kInviteLineSeenGapMs starts over (no continuity);
// it must outlast the slowest think, or a slow leader's clock would restart on every check and never reach the bound.
inline constexpr float        kInviteLineNear       = 25.0f;
inline constexpr std::int64_t kInviteSnapMs         = 5'000;
inline constexpr std::int64_t kInviteLineHoldMaxMs  = 20'000;
inline constexpr std::int64_t kInviteLineSeenGapMs  = 60'000; // over the slowest think (AWAY_THINK_EVERY), as joinHoldStaleMs

// What the inviter's route says now. lineFlat: flat distance to the current hop's zone line (negative: no line hop in
// this zone). sinceSnapMs: since its last stand snap to a zone line (negative: none known).
struct InviterLine
{
    bool          zoning{};      // charZoning, the R25 zone-in settle, or partyGapOpen
    float         lineFlat{ -1.0f };
    std::uint32_t line{};        // the line lineFlat is for
    std::int64_t  sinceSnapMs{ -1 };
    std::uint32_t snapLine{};    // the line that snap was for
};

// The per-leader line hold clock (kept by the caller between checks).
struct LineHoldClock
{
    bool          on{};
    std::uint32_t line{};
    std::int64_t  sinceMs{};
    std::int64_t  seenMs{};
};

enum class InviterHold : std::uint8_t
{
    Send,
    Zoning, // zoning / settle / gap: held, unbounded here (it ends by itself)
    Line,   // current hop is a zone line within kInviteLineNear
    Snap,   // snapped a stand to a zone line within kInviteSnapMs
    Bound,  // would hold for Line/Snap, but this line's hold is over kInviteLineHoldMaxMs: send
};

inline auto inviterHoldSends(const InviterHold hold) -> bool
{
    return hold == InviterHold::Send || hold == InviterHold::Bound;
}

// S415 R43: why a held join request waits, by the hold kind (bot_ai.cpp "keeps <name>'s join request: <why>").
inline auto inviterHoldWhy(const InviterHold hold) -> const char*
{
    switch (hold)
    {
        case InviterHold::Zoning: return "just zoned";
        case InviterHold::Line: return "at a zone line";
        case InviterHold::Snap: return "snapped to a zone line";
        case InviterHold::Bound:
        case InviterHold::Send: break;
    }
    return "not held";
}

inline auto inviterLineHold(const InviterLine& at, LineHoldClock& clock, const std::int64_t nowMs) -> InviterHold
{
    if (at.zoning)
    {
        clock.on = false;
        return InviterHold::Zoning;
    }
    const bool nearLine = at.lineFlat >= 0.0f && at.lineFlat <= kInviteLineNear;
    const bool snapped  = at.sinceSnapMs >= 0 && at.sinceSnapMs < kInviteSnapMs;
    if (!nearLine && !snapped)
    {
        clock.on = false;
        return InviterHold::Send;
    }
    const auto line = nearLine ? at.line : at.snapLine;
    if (!clock.on || clock.line != line || nowMs - clock.seenMs > kInviteLineSeenGapMs)
    {
        clock = { true, line, nowMs, nowMs };
    }
    clock.seenMs = nowMs;
    if (nowMs - clock.sinceMs >= kInviteLineHoldMaxMs)
    {
        return InviterHold::Bound;
    }
    return nearLine ? InviterHold::Line : InviterHold::Snap;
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

// GP_SERV_COMMAND_PARTYREQ_STATUS::Stopped. The asker cancelled, or the request timed out.
inline constexpr std::uint8_t kPartyReqStopped = 1;

inline auto partyReqStopped(const std::uint8_t status) -> bool
{
    return status == kPartyReqStopped;
}

// In a party and not leading it: a join this bot held as leader is no longer its to answer.
// No party: it can still invite. Leading: it answers.
inline auto heldJoinUnanswerable(const bool inParty, const bool leading) -> bool
{
    return inParty && !leading;
}

// Replay one held join this tick. A fresh request this tick goes first. A zoning hold waits.
inline auto replayHeldJoin(const bool freshRequest, const bool zoningHold) -> bool
{
    return !freshRequest && !zoningHold;
}

// The held list was for a party this bot led. Leaving that party, or no longer leading it, drops the rows.
// A bot who was already solo still answers (wasInParty and wasLeading are both false).
inline auto heldJoinsDropped(const bool wasInParty, const bool wasLeading, const bool inParty, const bool leading) -> bool
{
    if (wasLeading && !leading)
    {
        return true;
    }
    if (wasInParty && !inParty)
    {
        return true;
    }
    return heldJoinUnanswerable(inParty, leading);
}

// joinRequest holds one asker per tick. A second, different Requesting packet is kept on the held list.
inline auto holdExtraJoin(const bool slotFull, const bool sameAsker) -> bool
{
    return slotFull && !sameAsker;
}

// Drop one asker. True when a row was removed. The in-tick request is the caller's to clear.
template <typename Rows>
inline auto eraseHeldJoin(Rows& rows, const std::uint32_t asker) -> bool
{
    const auto before = rows.size();
    std::erase_if(rows, [&](const auto& row) { return row.first == asker; });
    return rows.size() != before;
}

} // namespace bots
