// stripJunkTail, replyProblem, guardReply, and the retry breaker. No server.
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
    if (stripped != text || !reason.empty())
    {
        std::cerr << "FAIL kept " << label << " stripped [" << stripped << "] reason [" << reason << "]\n";
        ++gFailed;
    }
}

void expectGuard(const std::string_view label, const std::string& text, const std::string_view wantText, const std::string_view wantProblem)
{
    const auto got = bots::guardReply(text);
    if (got.text != wantText || got.problem != wantProblem)
    {
        std::cerr << "FAIL guard " << label << " text [" << got.text << "] problem [" << got.problem << "] want [" << wantText << "] ["
                  << wantProblem << "]\n";
        ++gFailed;
    }
}

void expectWire(const std::string_view label, const std::string& text, const std::string_view wantText, const std::string_view wantProblem)
{
    const auto got = bots::asciiWire(text);
    if (got.text != wantText || got.problem != wantProblem)
    {
        std::cerr << "FAIL wire " << label << " text [" << got.text << "] problem [" << got.problem << "] want [" << wantText << "] ["
                  << wantProblem << "]\n";
        ++gFailed;
    }
}

void expectSame(const std::string_view label, const std::string& got, const std::string_view want)
{
    if (got != want)
    {
        std::cerr << "FAIL " << label << " got [" << got << "] want [" << want << "]\n";
        ++gFailed;
    }
}

int main()
{
    const std::string fffd = "\xEF\xBF\xBD";

    expectReason("zeros", "0000000000000000000000000", "repeated character");
    expectReason("ten a", "aaaaaaaaaa", "repeated character");
    expectKept("six a", "aaaaaa");
    expectKept("nine a", "aaaaaaaaa");
    expectKept("Nooooooo", "Nooooooo");
    expectReason("all nines alone", "99999999", "fewer than 3 letters");
    expectReason("symbols", "@@@@@@", "repeated character");
    expectReason("under half", "abc@@@@@", "letters under half");
    expectKept("exclaim run", "abc!!!!!");
    expectKept("wait dots", "wait......");
    expectKept("wait bangs", "Lv75 DRK lf party!!!!!!");

    expectStrip("d???", "...low aggro! d???", "...low aggro!");
    expectKept("after d??? strip posts", "...low aggro!");
    expectGuard("d??? guard", "...low aggro! d???", "...low aggro!", "");
    expectStrip("quiet junk", "PASS d???", "PASS");
    expectStrip("question mark", "coming?", "coming?");
    expectKept("question mark posts", "coming?");
    expectStrip("ok?", "ok?", "ok?");
    expectStrip("you ok?", "you ok?", "you ok?");
    expectStrip("you up?", "you up?", "you up?");
    expectKept("you up? posts", "you up?");
    expectStrip("got it?", "got it?", "got it?");
    expectStrip("need a healer?", "need a healer?", "need a healer?");
    expectStrip("space hides question", "hello? ", "hello? ");
    expectStrip("space hides d???", "low aggro! d??? ", "low aggro!");
    expectStrip("plain trailing space", "hello ", "hello ");
    expectStrip("is it??", "is it??", "is it??");
    expectKept("is it?? posts", "is it??");
    expectStrip("can we go??", "can we go??", "can we go??");
    expectStrip("where r u??", "where r u??", "where r u??");
    expectStrip("what?!", "what?!", "what?!");
    expectStrip("don't??", "don't??", "don't??");
    expectKept("don't?? posts", "don't??");

    expectReason("fffd middle", "hello" + fffd + "there", "replacement character");
    expectGuard("mid fffd", "pulling" + fffd + "now", "", "replacement character");
    expectStrip("fffd tail", "hello" + fffd, "hello");
    expectGuard("fffd tail posts", "hello" + fffd, "hello", "");
    expectStrip("space hides fffd", std::string("hello") + fffd + " ", "hello");
    expectKept("fffd tail posts", "hello");
    expectStrip("fffd fragment", "low aggro! d" + fffd, "low aggro!");
    expectStrip("fffd on pass", "PASS d" + fffd, "PASS");
    expectStrip("don't fffd", "don't" + fffd, "don't");
    expectStrip("15m fffd", "selling for 15m" + fffd, "selling for 15m");
    expectKept("15m posts", "selling for 15m");
    expectStrip("got it fffd", "got it" + fffd, "got it");
    expectKept("got it posts", "got it");
    expectStrip("low mp fffd", "low mp" + fffd, "low mp");
    expectKept("low mp posts", "low mp");
    expectGuard("all fffd", fffd + fffd + fffd, "", "replacement character");
    expectGuard("blank", "", "", "");

    expectKept("price 15000", "selling for 15000");
    expectKept("price 10000000", "selling for 10000000");
    expectKept("price 99999999", "selling for 99999999");
    expectReason("long digit", "selling for 123456789", "digit run");
    expectReason("zero price", "selling for 00000000", "repeated character");
    expectReason("leading zeros", "hello there 0000001", "repeated character");
    expectKept("time", "back at 18:00");
    expectKept("time ok", "18:00 ok?");
    expectKept("clock only", "12:30");
    expectKept("at clock", "at 12:30");
    expectKept("x3 price", "x3 @ 12000 ea");
    expectKept("gil groups", "gil: 1,000,000");
    expectKept("wts", "wts 15000");
    expectKept("level", "Lv75");
    expectKept("jobs", "WHM75/BLM37");

    expectKept("ok", "ok");
    expectKept("OK!", "OK!");
    expectKept("lol", "lol");
    expectKept("gg", "gg");
    expectKept("ok dots", "ok...");
    expectKept("ok emoticon", "ok -,-");
    expectKept("o/", "o/");
    expectKept("wave", "\\o/");
    expectKept("smile", ":)");
    expectKept("frown", ":(");
    expectKept("caret", "^^");
    expectKept("xd", "XD");
    expectKept("colon d", ":D");
    expectKept("shy", "-,-");
    expectReason("xx", "xx", "fewer than 3 letters");
    expectReason("scattered ok", "0 o 0 k", "fewer than 3 letters");
    expectReason("split gg", "g!g!", "fewer than 3 letters");

    expectReason("invalid utf-8", "go\xFFhome", "invalid utf-8");
    expectStrip("invalid tail", "hello\xFF", "hello");
    expectReason("truncated end", "hello\xE3\x81", "invalid utf-8");
    expectReason("overlong 2", "\xC0\xAF", "invalid utf-8");
    expectReason("overlong 3", "\xE0\x80\xAF", "invalid utf-8");
    expectReason("surrogate", "\xED\xA0\x80", "invalid utf-8");
    expectReason("past unicode", "\xF4\x90\x80\x80", "invalid utf-8");
    expectGuard("truncated middle", "hel\xE3\x81lo", "", "invalid utf-8");
    expectReason("control", "go\x01home", "control character");
    expectReason("c1 nel", "hi\xC2\x85there", "control character");
    expectReason("zero width", "hi\xE2\x80\x8Bthere", "invisible character");
    expectReason("bidi", "hi\xE2\x80\xAEthere", "invisible character");
    expectKept("sentence", "pulling the bats now");

    expectReason("word loop", "the the the the the", "repeated word");
    expectKept("four the", "the the the the");

    expectKept("japanese", "よろしくお願いします");
    expectKept("ryoukai", "了解");
    expectKept("hai", "はい");
    expectStrip("japanese tail", std::string("よろしく") + fffd, "よろしく");
    expectKept("japanese tail posts", "よろしく");
    expectKept("wave dash", "よろしく〜");
    expectKept("fullwidth wave", "よろしく～");
    expectKept("iteration", "色々");
    expectKept("auto translate", "よろしく【パーティ】");
    expectKept("fullwidth paren", "こちらこそ（笑）");
    expectStrip("question jp", "いいですか?", "いいですか?");
    expectKept("question jp posts", "いいですか?");
    expectKept("cafe", "café");
    expectStrip("cafe fffd", std::string("café") + fffd, "café");
    expectStrip("said go", "said \"go\"", "said \"go\"");
    expectKept("said go posts", "said \"go\"");
    expectStrip("curly go", "said \xE2\x80\x9Cgo\xE2\x80\x9D", "said \xE2\x80\x9Cgo\xE2\x80\x9D");
    expectKept("curly go posts", "said \xE2\x80\x9Cgo\xE2\x80\x9D");
    expectStrip("guillemet", "said «go»", "said «go»");
    expectKept("guillemet posts", "said «go»");

    expectSame("curly quotes", bots::chatguard::normalizePunct("said \xE2\x80\x9Cgo\xE2\x80\x9D"), "said \"go\"");
    expectSame("curly apostrophe", bots::chatguard::normalizePunct("don\xE2\x80\x99t"), "don't");
    expectSame("em dash", bots::chatguard::normalizePunct("wait\xE2\x80\x94here"), "wait-here");
    expectSame("ellipsis", bots::chatguard::normalizePunct("wait\xE2\x80\xA6"), "wait...");
    expectSame("fffd kept", bots::chatguard::normalizePunct("pulling" + fffd + "now"), "pulling" + fffd + "now");
    expectWire("cafe", "café", "caf", "");
    expectWire("hello", "hello", "hello", "");
    expectWire("kana bang", "はい!", "", "fewer than 3 letters");
    expectWire("kana dots", "あい...", "", "fewer than 3 letters");

    {
        bots::chatguard::RejectBreaker breaker;
        const auto                     trip = [&](const std::int64_t now, const bool want)
        {
            const auto got = bots::chatguard::noteBadReply(breaker, now);
            if (got != want)
            {
                std::cerr << "FAIL retry at " << now << " got " << got << " want " << want << "\n";
                ++gFailed;
            }
        };
        trip(0, true);
        trip(1000, true);
        trip(2000, true);
        trip(3000, true);
        trip(4000, false);
        trip(5000, false);
        trip(4000 + bots::chatguard::kSkipRetryMs - 1, false);
        trip(4000 + bots::chatguard::kSkipRetryMs, true);
    }
    {
        bots::chatguard::RejectBreaker breaker;
        const auto                     trip = [&](const std::int64_t now, const bool want)
        {
            const auto got = bots::chatguard::noteBadReply(breaker, now);
            if (got != want)
            {
                std::cerr << "FAIL window at " << now << " got " << got << " want " << want << "\n";
                ++gFailed;
            }
        };
        trip(0, true);
        trip(1000, true);
        trip(2000, true);
        trip(3000, true);
        trip(bots::chatguard::kRejectWindowMs + 1, true);
    }
    {
        bots::chatguard::RejectBreaker breaker;
        if (!bots::chatguard::noteBadReply(breaker, 0))
        {
            std::cerr << "FAIL good-reset first\n";
            ++gFailed;
        }
        bots::chatguard::noteGoodReply(breaker);
        for (int n = 0; n < 4; ++n)
        {
            if (!bots::chatguard::noteBadReply(breaker, 1000 + n))
            {
                std::cerr << "FAIL good-reset streak " << n << "\n";
                ++gFailed;
            }
        }
    }
    {
        bots::chatguard::RejectBreaker breaker;
        for (int n = 0; n < 4; ++n)
        {
            if (!bots::chatguard::noteBadReply(breaker, n * 1000))
            {
                std::cerr << "FAIL skip-holds arm " << n << "\n";
                ++gFailed;
            }
        }
        if (bots::chatguard::noteBadReply(breaker, 4000))
        {
            std::cerr << "FAIL skip-holds trip\n";
            ++gFailed;
        }
        bots::chatguard::noteGoodReply(breaker);
        if (bots::chatguard::noteBadReply(breaker, 5000))
        {
            std::cerr << "FAIL skip-holds after good\n";
            ++gFailed;
        }
    }
    {
        bots::chatguard::RejectLog log;
        const auto                 first = bots::chatguard::noteRejectLog(log, 0);
        const auto                 held  = bots::chatguard::noteRejectLog(log, 1000);
        const auto                 later = bots::chatguard::noteRejectLog(log, bots::chatguard::kRejectLogMs);
        if (!first.emit || first.more != 0 || held.emit || !later.emit || later.more != 1)
        {
            std::cerr << "FAIL log throttle emit " << first.emit << "/" << held.emit << "/" << later.emit << " more " << later.more << "\n";
            ++gFailed;
        }
    }

    if (gFailed != 0)
    {
        std::cerr << gFailed << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
