// stripJunkTail and replyProblem. No server.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/chat_guard_test.cc -o /tmp/chat_guard_test && /tmp/chat_guard_test

#include "bot_chat_guard.h"

#include <iostream>
#include <string>
#include <string_view>

int gFailed = 0;

void expectStrip(const std::string_view label, const std::string& text, const std::string_view want)
{
    const auto got = bots::stripJunkTail(text);
    if (got != want)
    {
        std::cerr << "FAIL strip " << label << " got [" << got << "] want [" << want << "]\n";
        ++gFailed;
    }
}

void expectReason(const std::string_view label, const std::string_view text, const std::string_view want)
{
    const auto got = bots::replyProblem(text);
    if (got != want)
    {
        std::cerr << "FAIL reason " << label << " got [" << got << "] want [" << want << "]\n";
        ++gFailed;
    }
}

void expectKept(const std::string_view label, const std::string& text)
{
    const auto stripped = bots::stripJunkTail(text);
    const auto reason   = bots::replyProblem(stripped);
    if (!reason.empty())
    {
        std::cerr << "FAIL kept " << label << " stripped [" << stripped << "] reason [" << reason << "]\n";
        ++gFailed;
    }
}

int main()
{
    expectReason("zeros", "0000000000000000000000000", "repeated character");
    expectReason("six a", "aaaaaa", "repeated character");
    expectReason("all nines alone", "99999999", "fewer than 3 letters");

    expectStrip("d???", "...low aggro! d???", "...low aggro!");
    expectKept("d??? posts", "...low aggro! d???");
    expectStrip("question mark", "coming?", "coming");
    expectKept("question mark posts", "coming?");
    expectStrip("ok?", "ok?", "ok");
    expectStrip("you ok?", "you ok?", "you ok");
    expectStrip("you up?", "you up?", "you up");
    expectKept("you up? posts", "you up?");
    expectStrip("got it?", "got it?", "got it");
    expectStrip("quiet junk", "PASS d???", "PASS");
    expectStrip("space hides question", "hello? ", "hello");
    expectStrip("space hides d???", "low aggro! d??? ", "low aggro!");
    expectStrip("plain trailing space", "hello ", "hello ");

    const std::string fffd = "\xEF\xBF\xBD";
    expectReason("fffd middle", "hello" + fffd + "there", "replacement character");
    expectStrip("fffd tail", "hello" + fffd, "hello");
    expectStrip("space hides fffd", std::string("hello") + fffd + " ", "hello");
    expectKept("fffd tail posts", "hello" + fffd);
    expectStrip("fffd fragment", "low aggro! d" + fffd, "low aggro!");

    expectKept("price 15000", "selling for 15000");
    expectKept("price 10000000", "selling for 10000000");
    expectKept("price 99999999", "selling for 99999999");
    expectReason("long digit", "selling for 123456789", "digit run");
    expectReason("zero price", "selling for 00000000", "repeated character");
    expectKept("time", "back at 18:00");

    expectKept("ok", "ok");
    expectKept("OK!", "OK!");
    expectKept("lol", "lol");
    expectKept("gg", "gg");
    expectReason("xx", "xx", "fewer than 3 letters");
    expectReason("under half", "abc!!!!!", "letters under half");

    expectReason("invalid utf-8", "go\xFFhome", "invalid utf-8");
    expectStrip("invalid tail", "hello\xFF", "hello");
    expectReason("control", "go\x01home", "control character");
    expectKept("sentence", "pulling the bats now");

    expectKept("japanese", "よろしくお願いします");
    expectStrip("japanese tail", std::string("よろしく") + fffd, "よろしく");
    expectKept("japanese tail posts", std::string("よろしく") + fffd);

    if (gFailed != 0)
    {
        std::cerr << gFailed << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
