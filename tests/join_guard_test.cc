// S415 R12: the party-row guard before a bot accepts an invite (bot_join_guard.h). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/join_guard_test.cc -o /tmp/join_guard_test && /tmp/join_guard_test

#include "bot_join_guard.h"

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
        check(std::string_view(joinGuardText(c)) == "inviter between zones", "leader gap text");
        check(joinGuard(clear, true, gapRow, kJoinWaitMs).step == JoinGuard::Skip, "leader gap declined after the wait");
    }
    // A leader still zoning (no row yet): held as well, the server may find the old entity.
    check(joinGuard(clear, true, zoning, 0).step == JoinGuard::Wait, "leader zoning held");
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
        check(std::string_view(joinGuardText(c)) == "own party row", "self text");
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

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "join_guard ok (" << cases << " cases)\n";
    return 0;
}
