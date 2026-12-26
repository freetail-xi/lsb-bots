// S415 R12: the party-row guard before a bot accepts an invite (bot_join_guard.h). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/join_guard_test.cc -o /tmp/join_guard_test && /tmp/join_guard_test

#include "bot_join_guard.h"

#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>

namespace
{

int failed = 0;
int cases  = 0;

void check(const bool ok, const std::string& what)
{
    ++cases;
    if (!ok)
    {
        ++failed;
        std::cerr << "FAIL " << what << "\n";
    }
}

} // namespace

int main()
{
    using namespace bots;
    const JoinSide clear{};
    const JoinSide inParty{ .inParty = true };
    const JoinSide staleRow{ .row = true };
    const JoinSide gapRow{ .row = true, .gap = true };
    const JoinSide zoning{ .gap = true };

    // The plain case: nobody has a row.
    check(joinGuard(clear, true, clear, 0).step == JoinGuard::Accept, "clear accepts");
    check(joinGuard(clear, false, clear, 0).step == JoinGuard::Accept, "inviter elsewhere accepts");
    // An inviter who leads (or is in) a party: a plain AddMember.
    check(joinGuard(clear, true, inParty, 0).step == JoinGuard::Accept, "inviter in party accepts");
    // The 41.5.8 duplicate: the leader between zones, row there, pointer not back yet. Held, then declined.
    {
        const auto c = joinGuard(clear, true, gapRow, 0);
        check(c.step == JoinGuard::Wait && c.inviterSide, "leader gap held");
        check(std::string_view(joinGuardText(c)) == "inviter's party row, inviter between zones", "leader gap text");
        check(std::string_view(joinGuardLead(c)) == "already in a party", "leader gap lead");
        check(joinGuard(clear, true, gapRow, kJoinWaitMs).step == JoinGuard::Skip, "leader gap declined after the wait");
    }
    // A leader still zoning (no row yet): held as well, the server may find the old entity.
    {
        // S415 R13 (finding 7): a zoning-only hold does not say "already in a party".
        const auto c = joinGuard(clear, true, zoning, 0);
        check(c.step == JoinGuard::Wait && c.inviterSide, "leader zoning held");
        check(std::string_view(joinGuardLead(c)) == "between zones", "leader zoning lead");
        check(std::string_view(joinGuardText(c)) == "inviter zoning", "leader zoning text");
        check(std::string_view(joinGuardLead(joinGuard(zoning, true, clear, 0))) == "between zones", "self zoning lead");
    }
    // A leftover leader row that releaseStaleParty could not drop: declined.
    {
        const auto c = joinGuard(clear, true, staleRow, 0);
        check(c.step == JoinGuard::Skip && c.inviterSide, "leader stale row skipped");
        check(std::string_view(joinGuardText(c)) == "inviter has a party row", "leader stale text");
    }
    // The accepting bot's own side.
    {
        const auto c = joinGuard(inParty, true, clear, 0);
        check(c.step == JoinGuard::Skip && !c.inviterSide, "self in party skipped");
        check(std::string_view(joinGuardText(c)) == "own party", "self text");
        check(std::string_view(joinGuardLead(c)) == "already in a party", "self lead");
    }
    check(joinGuard(staleRow, true, clear, 0).step == JoinGuard::Skip, "self stale row skipped");
    check(joinGuard(gapRow, true, clear, 0).step == JoinGuard::Wait, "self gap held");
    check(joinGuard(gapRow, true, clear, kJoinWaitMs + 1).step == JoinGuard::Skip, "self gap declined after the wait");
    check(joinGuard(zoning, true, clear, 0).step == JoinGuard::Wait, "self zoning held");
    // Own side first: a stale own row is skipped even when the inviter is fine.
    check(!joinGuard(staleRow, true, gapRow, 0).inviterSide, "own side named first");
    // An inviter on another map is not judged here.
    check(joinGuard(clear, false, staleRow, 0).step == JoinGuard::Accept, "unknown inviter not judged");
    check(std::string_view(joinGuardText({})) == "accept", "accept text");

    // S415 R13 (finding 4): the inviter was held for (between zones here) and is now gone from this map: still held
    // until the wait is over, then declined; never accepted on its way into another map.
    {
        const auto c = joinGuard(clear, false, clear, 3'000, true);
        check(c.step == JoinGuard::Wait && c.inviterSide && c.why == JoinWhy::Left, "inviter left while held: held");
        check(std::string_view(joinGuardLead(c)) == "between zones", "inviter left lead");
        check(joinGuard(clear, false, clear, kJoinWaitMs, true).step == JoinGuard::Skip, "inviter left: declined after the wait");
        check(joinGuard(clear, false, clear, 0, false).step == JoinGuard::Accept, "inviter elsewhere, never held: accepts");
        // Back on this map with its party pointer: a plain AddMember.
        check(joinGuard(clear, true, inParty, 3'000, true).step == JoinGuard::Accept, "inviter back with a party: accepts");
        // Own side still first.
        check(joinGuard(staleRow, false, clear, 0, true).step == JoinGuard::Skip && !joinGuard(staleRow, false, clear, 0, true).inviterSide,
              "own row before the left inviter");
    }
    // S415 R14: an inviter not on this map with a party row (or seen here for this invite) is held until the wait,
    // then accepted; a genuine cross-map inviter (no row, never here) is not delayed.
    {
        const auto c = joinGuard(clear, false, clear, 0, false, true);
        check(c.step == JoinGuard::Wait && c.inviterSide && c.why == JoinWhy::Away, "inviter away with a row: held");
        check(std::string_view(joinGuardLead(c)) == "between zones", "inviter away lead");
        check(joinGuard(clear, false, clear, kJoinWaitMs - 1, false, true).step == JoinGuard::Wait, "inviter away: held until the wait");
        const auto after = joinGuard(clear, false, clear, kJoinWaitMs, false, true);
        check(after.step == JoinGuard::Accept && after.why == JoinWhy::Away, "inviter away: accepted after the wait");
        check(joinGuard(clear, false, clear, 0, false, false).step == JoinGuard::Accept && joinGuard(clear, false, clear, 0, false, false).why == JoinWhy::None,
              "cross-map inviter with no row: not delayed");
        // On this map the inviter's own side decides; away is only for an inviter not here.
        check(joinGuard(clear, true, inParty, 0, false, true).step == JoinGuard::Accept, "inviter here with a party: away ignored");
        // Held for it here first, then gone: the R13 rule (decline after the wait) wins.
        check(joinGuard(clear, false, clear, kJoinWaitMs, true, true).step == JoinGuard::Skip, "held then left: declined, not accepted");
        // Own side still first.
        check(joinGuard(staleRow, false, clear, 0, false, true).step == JoinGuard::Skip, "own row before the away inviter");
        check(joinGuard(clear, false, clear, 0, false, true, 5'000).step == JoinGuard::Wait &&
                  joinGuard(clear, false, clear, 5'000, false, true, 5'000).step == JoinGuard::Accept,
              "away wait follows maxWaitMs");
    }
    // S415 R13 (finding 6): the hold restarts only for a new invite, not on a gap between asks.
    {
        const auto stale = joinHoldStaleMs(400);
        check(stale == 60'000, "stale net a minute at the default think");
        check(joinHoldStaleMs(15 * 400 * 20) == 3 * 15 * 400 * 20, "stale net three slow thinks");
        check(joinHoldRestart(false, false, 0, stale), "no hold: start");
        check(joinHoldRestart(true, false, 0, stale), "another inviter: restart");
        check(!joinHoldRestart(true, true, 6'000, stale), "a 6 s think gap keeps the clock (AWAY_THINK_EVERY 15)");
        check(!joinHoldRestart(true, true, 20'000, stale), "a 20 s skipped ask keeps the clock");
        check(joinHoldRestart(true, true, stale + 1, stale), "the safety net restarts");
        // A stuck inviter asked every 6 s: the clock runs on, the 10 s ends in a decline.
        std::int64_t since = 0;
        std::int64_t at    = 0;
        JoinGuard    step  = JoinGuard::Wait;
        for (int ask = 0; ask < 5 && step == JoinGuard::Wait; ++ask, at += 6'000)
        {
            if (joinHoldRestart(ask > 0, true, ask > 0 ? 6'000 : 0, stale))
            {
                since = at;
            }
            step = joinGuard(clear, true, zoning, at - since).step;
        }
        check(step == JoinGuard::Skip, "stuck zoning inviter declined within the wait");
    }

    // S415 R36: check first, as the server's IPC path does before AddMember(id).
    check(inviterRowAlone(1, true), "away inviter's row alone in its party: stale, declined");
    check(!inviterRowAlone(0, true), "away inviter with no row: a new party, accepted");
    check(!inviterRowAlone(3, true), "away inviter's row in a live party: accepted");
    // S415 R36b: a real player's trust party has exactly one row and is live.
    check(!inviterRowAlone(1, false), "away real-player inviter with trusts only (one row): accepted");
    check(playerAcceptHeld(JoinSide{ false, true, false }), "player accept: bot inviter with a row and no party is held");
    check(playerAcceptHeld(JoinSide{ false, true, true }), "player accept: bot inviter's row between zones is held");
    // S415 R36b: zoning with no row: nothing to insert twice, the accept goes through.
    check(!playerAcceptHeld(JoinSide{ false, false, true }), "player accept: bot inviter zoning with no row goes through");
    check(!playerAcceptHeld(JoinSide{ true, true, false }), "player accept: bot inviter with its party goes through");
    check(!playerAcceptHeld(JoinSide{ false, false, false }), "player accept: bot inviter with no row goes through");

    // S415 R40: the inviter's line hold (Voth '445', 41.5.22: invited 3.5 s before zoning out at z310).
    {
        const auto line = [](const float flat, const std::int64_t snapMs = -1)
        {
            InviterLine at;
            at.lineFlat    = flat;
            at.line        = 310;
            at.sinceSnapMs = snapMs;
            at.snapLine    = 310;
            return at;
        };
        LineHoldClock clock;
        check(inviterLineHold(line(-1.0f), clock, 0) == InviterHold::Send, "no line hop, no snap: sent");
        check(!clock.on, "no hold: no clock");
        check(inviterLineHold(line(60.0f), clock, 0) == InviterHold::Send, "line 60 yalms off: sent");
        // Voth at 07:58:08.345: walking to z310, close to it, before the snap.
        check(inviterLineHold(line(18.0f), clock, 1'000) == InviterHold::Line, "Voth: line hop 18 yalms off: held");
        check(inviterLineHold(line(kInviteLineNear), clock, 1'400) == InviterHold::Line, "line hop at exactly the near edge: held");
        check(clock.on && clock.sinceMs == 1'000, "the hold clock starts at the first held check");
        check(!inviterHoldSends(InviterHold::Line) && !inviterHoldSends(InviterHold::Snap) && !inviterHoldSends(InviterHold::Zoning), "held kinds do not send");
        check(inviterHoldSends(InviterHold::Bound) && inviterHoldSends(InviterHold::Send), "send kinds send");
        check(std::string(inviterHoldWhy(InviterHold::Zoning)) == "just zoned" && std::string(inviterHoldWhy(InviterHold::Line)) == "at a zone line" &&
                  std::string(inviterHoldWhy(InviterHold::Snap)) == "snapped to a zone line",
              "R43: a held join request names its hold kind (a line / snap hold is not 'just zoned')");
        // Snapped, then the walk target moved on (or no line hop left): the snap window holds alone.
        check(inviterLineHold(line(-1.0f, 0), clock, 2'000) == InviterHold::Snap, "snapped just now: held");
        check(inviterLineHold(line(-1.0f, kInviteSnapMs - 1), clock, 3'000) == InviterHold::Snap, "snapped 4.999 s ago: held");
        check(inviterLineHold(line(-1.0f, kInviteSnapMs), clock, 4'000) == InviterHold::Send, "snapped 5 s ago, no line near: sent");
        check(!clock.on, "sent: clock off");
        // Zoning wins and is not bounded here.
        InviterLine zoning = line(10.0f, 0);
        zoning.zoning      = true;
        check(inviterLineHold(zoning, clock, 5'000) == InviterHold::Zoning, "zoning: held");
        check(!clock.on, "zoning: the line clock starts over after the zone-in");
        zoning.lineFlat = -1.0f;
        zoning.sinceSnapMs = -1;
        check(inviterLineHold(zoning, clock, 99'000'000) == InviterHold::Zoning, "zoning (or gap) with nothing else: held");
    }
    {
        // Bounded: a leader stuck at a line invites again after kInviteLineHoldMaxMs on that same line.
        LineHoldClock clock;
        InviterLine   at;
        at.lineFlat = 4.0f;
        at.line     = 7;
        std::int64_t t = 100'000;
        check(inviterLineHold(at, clock, t) == InviterHold::Line, "stuck at a line: held at first");
        for (; t < 100'000 + kInviteLineHoldMaxMs - 400; t += 400)
        {
            if (inviterLineHold(at, clock, t) != InviterHold::Line)
            {
                break;
            }
        }
        check(t >= 100'000 + kInviteLineHoldMaxMs - 400, "held every 400 ms tick up to the bound");
        check(inviterLineHold(at, clock, 100'000 + kInviteLineHoldMaxMs) == InviterHold::Bound, "stuck at a line for the bound: sent");
        check(inviterLineHold(at, clock, 100'000 + kInviteLineHoldMaxMs + 400) == InviterHold::Bound, "still stuck there next tick: keeps sending");
        // A slow think (AWAY_THINK_EVERY) checks seldom; the clock still reaches the bound.
        LineHoldClock slow;
        check(inviterLineHold(at, slow, 0) == InviterHold::Line, "slow think: held");
        check(inviterLineHold(at, slow, 12'000) == InviterHold::Line, "slow think 12 s later: held, same clock");
        check(inviterLineHold(at, slow, 24'000) == InviterHold::Bound, "slow think 24 s later: sent (not restarted)");
        // Moved away: sent at once, and the next approach is held afresh.
        InviterLine away = at;
        away.lineFlat    = 40.0f;
        check(inviterLineHold(away, clock, 200'000) == InviterHold::Send, "moved away from the line: sent");
        check(inviterLineHold(at, clock, 200'400) == InviterHold::Line, "back near the line: held again");
        // A different line restarts the hold (the next crossing).
        InviterLine next = at;
        next.line        = 8;
        check(inviterLineHold(next, clock, 200'000 + kInviteLineHoldMaxMs + 400) == InviterHold::Line, "next line: held afresh");
        // A clock not seen for over kInviteLineSeenGapMs starts over.
        LineHoldClock old{ true, 7, 0, 0 };
        check(inviterLineHold(at, old, kInviteLineSeenGapMs + 1) == InviterHold::Line && old.sinceMs == kInviteLineSeenGapMs + 1,
              "a stale clock starts over");
    }

    // A stopped join (cancel or timeout) leaves the queue. The asker behind them is invited, not blocked.
    {
        std::vector<std::pair<std::uint32_t, std::int64_t>> held{ { 11, 1 }, { 22, 2 } };
        check(partyReqStopped(kPartyReqStopped) && !partyReqStopped(0), "Stopped is the cancel and the timeout");
        check(eraseHeldJoin(held, 11) && held.size() == 1 && held.front().first == 22, "a stopped asker leaves; the next join stays");
        check(!eraseHeldJoin(held, 11) && held.size() == 1, "stopping twice does not drop the next asker");
        check(heldJoinUnanswerable(true, false), "a member is not the one who answers a held join");
        check(!heldJoinUnanswerable(true, true) && !heldJoinUnanswerable(false, false), "a leader and a solo bot still answer");
        check(!replayHeldJoin(true, false) && !replayHeldJoin(false, true) && replayHeldJoin(false, false),
              "a fresh request or a zoning hold is not replayed over the invite queue");
        check(!heldJoinsDropped(false, false, false, false), "a solo bot who was already solo still answers");
        check(heldJoinsDropped(true, true, false, false), "leaving the party drops held joins");
        check(heldJoinsDropped(true, true, true, false), "stopping leading drops held joins");
        check(!heldJoinsDropped(true, true, true, true), "still leading keeps held joins");
        check(holdExtraJoin(true, false) && !holdExtraJoin(false, false) && !holdExtraJoin(true, true),
              "a second asker this tick is held; the first and a repeat are not");
    }

    // PARTY_ZONE_INVITE_FIX: Rhuuna '361' and Werg '456'. The leader left its zone with its party pointer still set, the
    // invitee thought before the leader's zone-in in the same bot tick, and the accept came back at the next IPC pump.
    {
        check(inviterOffMap(true, true, true, false), "bot leader mid zone change, not found: off map");
        check(!inviterOffMap(false, true, true, false), "switch off: never off map");
        check(!inviterOffMap(true, false, true, false), "a real player's invite is never held");
        check(!inviterOffMap(true, true, true, true), "still on a zone list: the accept is handled at once");
        check(!inviterOffMap(true, true, false, false), "zoned in again, old targid: not held");

        const JoinSide left{ .inParty = true, .gap = true, .offMap = true };
        const auto     c = joinGuard(clear, true, left, 0);
        check(c.step == JoinGuard::Wait && c.inviterSide && c.why == JoinWhy::Zoning, "leader off map with a party: held");
        check(joinGuard(clear, true, left, kJoinWaitMs).step == JoinGuard::Skip, "leader off map: declined after the wait");
        check(joinGuard(clear, true, JoinSide{ .inParty = true, .gap = true }, 0).step == JoinGuard::Accept, "not off map: accepted as before");
        check(joinGuard(inParty, true, left, 0).step == JoinGuard::Skip, "own party still first");

        // The server's side of it, in the order of the log: bot tick (invitee, then the leader's zone-in), IPC pump, zone tick.
        const auto run = [&](const bool fixOn, const bool bot, int& duplicates, int& joinTick)
        {
            const bool onList = false; // the zone tick took the leader off its zone list
            bool pointer = true;  // the old character's party pointer
            bool loaded  = false; // the new character is in
            bool pending = true;
            bool held    = false;
            duplicates   = 0;
            joinTick     = -1;
            for (int tick = 0; tick < 5; ++tick)
            {
                bool message = false;
                if (pending)
                {
                    const JoinSide leader{ .inParty = pointer, .row = !pointer, .gap = !pointer || !loaded,
                                           .offMap = inviterOffMap(fixOn, bot, !loaded, onList) };
                    const auto g = joinGuard(clear, true, leader, tick * 400, held);
                    held         = held || g.step == JoinGuard::Wait;
                    message      = g.step == JoinGuard::Accept; // never found by the invite's old targid: always the world server
                    pending      = !message;
                }
                if (!loaded)
                {
                    loaded  = true;
                    pointer = false;
                }
                if (message)
                {
                    duplicates += pointer ? 0 : 1; // new CParty(inviter) over the live row
                    joinTick = tick;
                }
                pointer = true; // PostTick: ReloadParty
            }
        };
        int duplicates = 0;
        int joinTick   = 0;
        run(false, true, duplicates, joinTick);
        check(duplicates == 1 && joinTick == 0, "switch off: the leader's row is inserted twice");
        run(true, true, duplicates, joinTick);
        check(duplicates == 0 && joinTick == 1, "switch on: no second insert, joins one tick later");
        run(true, false, duplicates, joinTick);
        check(joinTick == 0, "a real player's invite: accepted at once");
    }

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "join_guard ok (" << cases << " cases)\n";
    return 0;
}
