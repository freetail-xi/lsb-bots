// ASK_SKIP_CHARS parsing. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/ask_skip_test.cc -o /tmp/ask_skip_test && /tmp/ask_skip_test

#include "bot_ask_skip.h"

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
    using bots::askskip::skips;

    check(!skips("", "Ddd"), "empty list skips nothing");
    check(!skips("", "ddd"), "empty list skips nothing, lower");
    check(!skips("   ", "Ddd"), "spaces only skips nothing");
    check(!skips(",,,", "Ddd"), "commas only skips nothing");

    check(skips("Ddd", "Ddd"), "Ddd skips Ddd");
    check(skips("Ddd", "ddd"), "Ddd skips ddd");
    check(skips("Ddd", "DDD"), "Ddd skips DDD");
    check(!skips("Ddd", "Dd"), "Ddd does not skip the prefix Dd");
    check(!skips("Ddd", "Dddx"), "Ddd does not skip the longer name Dddx");
    check(!skips("Dd", "Ddd"), "Dd does not skip Ddd");
    check(!skips("Dddx", "Ddd"), "Dddx does not skip Ddd");
    check(!skips("Ddd", "Foo"), "Ddd does not skip Foo");

    check(skips(" Ddd , Foo ", "Ddd"), "spaced list skips Ddd");
    check(skips(" Ddd , Foo ", "ddd"), "spaced list skips ddd");
    check(skips(" Ddd , Foo ", "Foo"), "spaced list skips Foo");
    check(skips(" Ddd , Foo ", "foo"), "spaced list skips foo");
    check(!skips(" Ddd , Foo ", "Dd"), "spaced list does not skip Dd");
    check(!skips(" Ddd , Foo ", "Dddx"), "spaced list does not skip Dddx");
    check(!skips(" Ddd , Foo ", "Fo"), "spaced list does not skip Fo");
    check(!skips(" Ddd , Foo ", "Food"), "spaced list does not skip Food");

    check(skips("Ddd\r", "Ddd"), "Ddd\\r skips Ddd");
    check(skips("Ddd\r", "ddd"), "Ddd\\r skips ddd");
    check(!skips("Ddd\r", "Dddx"), "Ddd\\r does not skip Dddx");
    check(skips("Ddd\n", "Ddd"), "Ddd\\n skips Ddd");
    check(skips("Ddd\r\n", "Ddd"), "Ddd\\r\\n skips Ddd");
    check(skips(" \tDdd\r\n ", "ddd"), "padded Ddd\\r\\n skips ddd");
    check(skips("Foo,\rDdd\n", "Ddd"), "comma then return skips Ddd");
    check(!skips("Ddd", "Ddd\r"), "the name itself is not trimmed");

    using bots::askskip::ListedAsk;
    using bots::askskip::ListedYes;
    using bots::askskip::NoteGate;
    using bots::askskip::listedOpenAsk;
    using bots::askskip::listedYes;
    using bots::askskip::noteGate;

    check(noteGate(false, false, true, true) == NoteGate::Ignore, "a say does not read the list");
    check(noteGate(true, false, false, false) == NoteGate::Ignore, "shout with helpers off and no ask");
    check(noteGate(false, true, false, false) == NoteGate::Ignore, "tell with helpers off and no ask");
    check(noteGate(true, false, true, false) == NoteGate::Check, "shout with helpers on checks the list");
    check(noteGate(false, true, false, true) == NoteGate::Check, "tell on an open ask checks the list");
    check(noteGate(true, false, false, true) == NoteGate::Check, "shout on an open ask checks the list");

    check(listedOpenAsk(false, false, true, false, false, false, false) == ListedAsk::Keep, "no open ask stays");
    check(listedOpenAsk(true, true, true, true, true, false, false) == ListedAsk::Keep, "help already started stays");
    check(listedOpenAsk(true, false, false, true, true, false, false) == ListedAsk::Keep, "a name that is not listed stays");
    check(listedOpenAsk(true, false, true, false, false, false, false) == ListedAsk::GiveUp, "listed, helpers off, gives up");
    check(listedOpenAsk(true, false, true, true, false, false, false) == ListedAsk::GiveUp, "listed, window closed, gives up");
    check(listedOpenAsk(true, false, true, true, true, true, true) == ListedAsk::GiveUp, "listed, window due, gives up");
    check(listedOpenAsk(true, false, true, true, true, false, false) == ListedAsk::CloseWait, "listed, window open, waits");
    check(listedOpenAsk(true, false, true, true, true, false, true) == ListedAsk::WaitOpen, "listed leader keeps the ask so the window is polled");

    check(listedYes(true, false, true, false) == ListedYes::Drop, "an open window keeps the hand");
    check(listedYes(false, true, true, false) == ListedYes::Drop, "a helper on the job keeps the hand");
    check(listedYes(false, false, false, false) == ListedYes::ClearHand, "no window and no party clears the hand");
    check(listedYes(false, false, true, true) == ListedYes::ClearHand, "a real player's party is not left");
    check(listedYes(false, false, true, false) == ListedYes::LeaveParty, "a bot-only party is left");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
