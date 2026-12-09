// distinctDead: the same member twice is one death. party_deaths_test.cc calls noteDeath.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/deaths_distinct_test.cc -o /tmp/deaths_distinct_test && /tmp/deaths_distinct_test

#include "bot_party_deaths.h"

#include <iostream>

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
    using namespace bots::partydeath;

    Book book;
    check(distinctDead(book, 1, 103) == 0, "an empty book: nobody");
    book.deaths.push_back(Death{ 1, 10, 103, 4, 1000 });
    book.deaths.push_back(Death{ 1, 10, 103, 4, 2000 });
    check(distinctDead(book, 1, 103) == 1, "the same member twice is one");
    book.deaths.push_back(Death{ 1, 11, 103, 4, 3000 });
    book.deaths.push_back(Death{ 1, 0, 103, 0, 4000 });
    check(distinctDead(book, 1, 103) == 3, "a second member, and member 0, each count");
    check(distinctDead(book, 2, 103) == 0, "another party's deaths do not count");
    check(distinctDead(book, 1, 104) == 0, "the same party in another zone does not count");
    book.deaths.push_back(Death{ 0, 7, 0, 1, 5000 });
    check(distinctDead(book, 0, 0) == 1, "party 0 in zone 0 is its own key");
    check(distinctDead(book, 1, 0) == 0, "party 1 has no death in zone 0");
    check(distinctDead(book, 0, 103) == 0, "party 0 has no death in zone 103");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
