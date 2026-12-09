// joinLower, joinPhrase and joinNeedsJob. join_words_test.cc calls asksToJoinWith.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/join_phrase_test.cc -o /tmp/join_phrase_test && /tmp/join_phrase_test

#include "bot_join_words.h"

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
    using namespace bots;

    check(joinLower("") == "" && joinLower("whm") == "whm", "empty and already lower stay");
    check(joinLower("Need A WHM") == "need a whm", "capitals drop");

    check(joinPhrase("room for one", "room") && joinPhrase("a room", "room"), "room as a word");
    check(!joinPhrase("broom", "room") && !joinPhrase("roomy", "room") && !joinPhrase("", "room"), "not inside a word, and not in silence");
    check(joinPhrase("room", "room") && !joinPhrase("room", ""), "the word itself, and an empty phrase is not a hit");
    check(joinPhrase("pt?", "pt"), "a question mark ends the word");

    // "need a <job>". war, run, pup and cor count only in capitals. "need a cure" is not a job.
    check(joinNeedsJob("need a whm") && joinNeedsJob("need whm") && joinNeedsJob("NEED A WHM"), "need a whm, with or without 'a'");
    check(!joinNeedsJob("need a cure") && !joinNeedsJob("whm") && !joinNeedsJob(""), "a cure, a bare job, and silence are not");
    check(!joinNeedsJob("need a war") && !joinNeedsJob("need a run") && !joinNeedsJob("need some pup") && !joinNeedsJob("need a cor"),
          "war, run, pup and cor in lower case are ordinary words");
    check(joinNeedsJob("need a WAR") && joinNeedsJob("need RUN") && joinNeedsJob("need some PUP") && joinNeedsJob("need a COR"),
          "those four count in capitals");
    check(joinNeedsJob("i need the one whm"), "fillers between need and the job still count");
    check(joinNeedsJob("need a an the whm"), "the fourth word after need is still read");
    // Four fillers, then the job. A non-filler such as "extra" stops the scan even with the cap removed.
    check(!joinNeedsJob("need a an the one whm"), "the fifth word after need is not read");
    check(!joinNeedsJob("we need"), "need with nothing after it");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
