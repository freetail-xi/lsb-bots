// Con gate and the death memory. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/solo_pick_test.cc -o /tmp/solo_pick_test && /tmp/solo_pick_test

#include "bot_solo_pick.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>

using bots::askDeathBook;
using bots::campPreyCounts;
using bots::charmedHi;
using bots::clearHuntFocus;
using bots::copyClusterNames;
using bots::crowdPickHi;
using bots::farmKillsBookedPlaceholder;
using bots::foldsPerMob;
using bots::huntToughest;
using bots::nameAvoided;
using bots::noteDeathSource;
using bots::orderedThisMob;
using bots::pickingHi;
using bots::preyPickOk;
using bots::readsDeathBook;
using bots::rememberDeath;
using bots::usesPickCap;

namespace
{

auto fail(const std::string& line) -> void
{
    std::cerr << "FAIL " << line << "\n";
}

} // namespace

int main()
{
    using bots::SoloCon;
    using bots::soloConAllowed;
    int failed = 0;

    const std::uint8_t cons[] = {
        static_cast<std::uint8_t>(SoloCon::TooWeak),
        static_cast<std::uint8_t>(SoloCon::IncrediblyEasyPrey),
        static_cast<std::uint8_t>(SoloCon::EasyPrey),
        static_cast<std::uint8_t>(SoloCon::DecentChallenge),
        static_cast<std::uint8_t>(SoloCon::EvenMatch),
        static_cast<std::uint8_t>(SoloCon::Tough),
        static_cast<std::uint8_t>(SoloCon::VeryTough),
        static_cast<std::uint8_t>(SoloCon::IncrediblyTough),
    };
    for (const std::uint8_t con : cons)
    {
        for (const bool party : { false, true })
        {
            for (const bool ordered : { false, true })
            {
                const bool want = party || ordered || con <= static_cast<std::uint8_t>(SoloCon::EvenMatch);
                if (soloConAllowed(con, party, ordered) != want)
                {
                    fail("con " + std::to_string(con) + " party " + std::to_string(party) + " ordered " + std::to_string(ordered));
                    ++failed;
                }
            }
        }
    }
    // A value past the table is still not a solo pick.
    if (soloConAllowed(200, false, false))
    {
        fail("unknown con allowed");
        ++failed;
    }
    if (!soloConAllowed(200, true, false) || !soloConAllowed(200, false, true))
    {
        fail("party or order rejected an unknown con");
        ++failed;
    }

    using clock = std::chrono::steady_clock;
    const auto t0 = clock::time_point{};
    bots::SoloDeaths book(3);
    book.remember(7, 108, "Onyx_Quadav", t0);
    if (!book.avoids(7, 108, "Onyx Quadav", t0 + std::chrono::minutes(29)))
    {
        fail("death still remembered inside 30 min");
        ++failed;
    }
    if (book.avoids(7, 108, "onyx quadav", t0 + bots::kSoloDeathFor))
    {
        fail("death remembered at 30 min");
        ++failed;
    }
    if (book.avoids(7, 109, "Onyx Quadav", t0) || book.avoids(8, 108, "Onyx Quadav", t0) || book.avoids(7, 108, "Amethyst Quadav", t0))
    {
        fail("death matched another bot, zone, or name");
        ++failed;
    }

    book.remember(7, 108, "old", t0);
    book.remember(7, 108, "new", t0 + bots::kSoloDeathFor);
    if (book.size() != 1 || book.avoids(7, 108, "old", t0 + bots::kSoloDeathFor) || !book.avoids(7, 108, "new", t0 + bots::kSoloDeathFor))
    {
        fail("expired row was kept");
        ++failed;
    }

    bots::SoloDeaths full(3);
    full.remember(1, 1, "a", t0);
    full.remember(1, 1, "b", t0);
    full.remember(1, 1, "c", t0);
    full.remember(1, 1, "b", t0 + std::chrono::minutes(1));
    full.remember(1, 1, "d", t0 + std::chrono::minutes(1));
    if (full.size() != full.cap() || full.avoids(1, 1, "a", t0) || !full.avoids(1, 1, "b", t0) || !full.avoids(1, 1, "d", t0))
    {
        fail("book grew past its cap or dropped the refreshed name");
        ++failed;
    }
    const auto before = full.size();
    full.remember(1, 1, "___", t0);
    full.remember(0, 1, "e", t0);
    if (full.size() != before)
    {
        fail("empty name or bot 0 was stored");
        ++failed;
    }

    // SAFE_SOLO_PICKS off. One row per function the switch changes, and the result is the
    // answer from before the gate (f7026fb). A Tough avoided mob is still allowed.
    const auto tough = static_cast<std::uint8_t>(SoloCon::Tough);
    const auto even  = static_cast<std::uint8_t>(SoloCon::EvenMatch);
    struct Row
    {
        const char* fn;
        int         got;
        int         want;
    };
    const Row off[] = {
        { "crowdPickHi", crowdPickHi(false, false), 1 },
        { "huntToughest", huntToughest(false, false, false), 1 },
        { "pickingHi", pickingHi(2, true, false), 2 },
        { "charmedHi", charmedHi(true, false), 2 },
        { "preyPickOk", preyPickOk(false, false, false, tough, true, false) ? 1 : 0, 1 },
        { "campPreyCounts", campPreyCounts(false, true) ? 1 : 0, 1 },
        { "clearHuntFocus", clearHuntFocus(false, false, false, false, false, false, false) ? 1 : 0, 0 },
        { "rememberDeath", rememberDeath(false, false) ? 1 : 0, 0 },
        { "orderedThisMob", preyPickOk(false, false, orderedThisMob(5, 9), tough, true, false) ? 1 : 0, 1 },
    };
    for (const auto& row : off)
    {
        if (row.got != row.want)
        {
            fail(std::string(row.fn) + " off path");
            ++failed;
        }
    }

    bots::DeathLook closed;
    bots::soloDeathBook().remember(7, 108, "Onyx Quadav", t0);
    if (nameAvoided(closed, 108, "Onyx Quadav", "Onyx_Quadav"))
    {
        fail("nameAvoided off path");
        ++failed;
    }
    bots::DeathLook open;
    open.on   = true;
    open.bot  = 7;
    open.tick = t0;
    if (!nameAvoided(open, 108, "Onyx Quadav", "other"))
    {
        fail("nameAvoided missed a stored name");
        ++failed;
    }
    if (nameAvoided(open, 109, "Onyx Quadav", "Onyx Quadav"))
    {
        fail("nameAvoided matched another zone");
        ++failed;
    }

    const Row on[] = {
        { "crowdPickHi on", crowdPickHi(false, true), 0 },
        { "crowdPickHi weak", crowdPickHi(true, false), 0 },
        { "huntToughest on", huntToughest(false, false, true), 0 },
        { "huntToughest party", huntToughest(true, false, true), 1 },
        { "huntToughest big", huntToughest(true, true, true), 3 },
        { "huntToughest big off", huntToughest(true, true, false), 3 },
        { "pickingHi on", pickingHi(2, true, true), 0 },
        { "pickingHi party", pickingHi(2, false, true), 2 },
        { "pickingHi low mage", pickingHi(-1, true, true), -1 },
        { "charmedHi on", charmedHi(true, true), 0 },
        { "charmedHi party", charmedHi(false, true), 2 },
        { "preyPickOk tough", preyPickOk(true, false, false, tough, false, false) ? 1 : 0, 0 },
        { "preyPickOk even", preyPickOk(true, false, false, even, false, false) ? 1 : 0, 1 },
        { "preyPickOk ordered", preyPickOk(true, false, true, tough, true, false) ? 1 : 0, 1 },
        { "preyPickOk other order", preyPickOk(true, false, orderedThisMob(5, 9), tough, false, false) ? 1 : 0, 0 },
        { "preyPickOk party", preyPickOk(true, true, false, tough, true, false) ? 1 : 0, 1 },
        { "preyPickOk nm", preyPickOk(true, false, false, tough, false, true) ? 1 : 0, 1 },
        { "preyPickOk nm death", preyPickOk(true, false, false, even, true, true) ? 1 : 0, 0 },
        { "campPreyCounts on", campPreyCounts(true, true) ? 1 : 0, 0 },
        { "campPreyCounts live", campPreyCounts(true, false) ? 1 : 0, 1 },
        { "clearHuntFocus on", clearHuntFocus(true, false, false, false, false, false, false) ? 1 : 0, 1 },
        { "clearHuntFocus order", clearHuntFocus(true, false, true, false, false, false, false) ? 1 : 0, 0 },
        { "rememberDeath on", rememberDeath(true, false) ? 1 : 0, 1 },
        { "rememberDeath party", rememberDeath(true, true) ? 1 : 0, 0 },
        { "orderedThisMob hit", orderedThisMob(5, 5) ? 1 : 0, 1 },
        { "orderedThisMob miss", orderedThisMob(5, 9) ? 1 : 0, 0 },
        { "orderedThisMob zero", orderedThisMob(0, 0) ? 1 : 0, 0 },
    };
    for (const auto& row : on)
    {
        if (row.got != row.want)
        {
            fail(std::string(row.fn));
            ++failed;
        }
    }

    // Item 1. 16ad477 left the den, startSolo, and seeking on the wide soloGaps high side
    // (+2 for BLU). The hunt caps that at Even Match, so a den of levels 21-22 was chosen
    // and then never fought. The chooser has to use the capped side. Weights, supply,
    // auction, grass, and the farm window stay wide. Switch off stays wide too.
    using bots::GapCaller;
    const int level = 20;
    const int wide  = 2;
    const int cap   = pickingHi(wide, true, true);
    const auto hiOf = [cap, wide](const GapCaller caller) { return usesPickCap(caller) ? cap : wide; };
    const auto overlaps = [](const int lo, const int hi, const int wantLo, const int wantHi) { return hi >= wantLo && lo <= wantHi; };
    const int  wantLo   = level - 1;
    if (cap != 0 || pickingHi(wide, true, false) != wide || pickingHi(wide, false, true) != wide)
    {
        fail("pick cap was not Even Match for an unpartied bot with the switch on");
        ++failed;
    }
    if (overlaps(21, 22, wantLo, level + hiOf(GapCaller::Den)))
    {
        fail("blue den of +1/+2 still counts");
        ++failed;
    }
    if (level + 1 <= level + hiOf(GapCaller::SoloStart))
    {
        fail("startSolo accepted a +1 camp");
        ++failed;
    }
    if (level + 1 <= level + hiOf(GapCaller::Seeking))
    {
        fail("startSeeking accepted a +1 camp");
        ++failed;
    }
    if (hiOf(GapCaller::Hunt) != cap || overlaps(21, 22, wantLo, level + hiOf(GapCaller::Hunt)))
    {
        fail("hunt high side is not the chooser's cap");
        ++failed;
    }
    const GapCaller wideCallers[] = { GapCaller::Weights, GapCaller::Supply, GapCaller::Auction, GapCaller::GrassAsk, GapCaller::GrassStart, GapCaller::FarmStart, GapCaller::FarmHunt };
    for (const auto caller : wideCallers)
    {
        if (hiOf(caller) != wide)
        {
            fail("wide window was capped");
            ++failed;
        }
    }

    // The book stays out of supply, the auction, crafting, selling, missions, and grass.
    // 2dfadcf put it back on the farm start and the craft farm fight. canFarmItem stayed
    // true, startFarm then found no place, and a booked placeholder left an NM camp wandering.
    using bots::BookCaller;
    const BookCaller keptOut[] = {
        BookCaller::CanFarm,    BookCaller::SupplyZone, BookCaller::Auction,    BookCaller::Craft,
        BookCaller::Sell,       BookCaller::Mission,    BookCaller::GrassAsk,   BookCaller::GrassStart,
        BookCaller::GrassFight, BookCaller::FarmStart,  BookCaller::FarmHunt,   BookCaller::Blue,
        BookCaller::Seeking,
    };
    for (const auto caller : keptOut)
    {
        if (readsDeathBook(caller))
        {
            fail("death book read outside the solo hunt");
            ++failed;
        }
    }
    const BookCaller keptIn[] = { BookCaller::LivePick, BookCaller::SoloCluster };
    for (const auto caller : keptIn)
    {
        if (!readsDeathBook(caller))
        {
            fail("death book left the solo hunt");
            ++failed;
        }
    }
    if (readsDeathBook(BookCaller::GrassAsk) != readsDeathBook(BookCaller::GrassStart) ||
        readsDeathBook(BookCaller::GrassFight) != readsDeathBook(BookCaller::FarmHunt))
    {
        fail("grass paths disagree");
        ++failed;
    }
    // Item 1. The ask (canFarmItem) and the start have to agree, or a supply farm
    // becomes Take::Later for half an hour after one death.
    if (readsDeathBook(BookCaller::CanFarm) != readsDeathBook(BookCaller::FarmStart) || readsDeathBook(BookCaller::FarmStart))
    {
        fail("farm ask and start disagree");
        ++failed;
    }
    // Item 2. blueBestDen does not read the book. runBlue must not either, or the
    // mage walks back to the den and swings at nothing. The Even Match cap stays.
    if (readsDeathBook(BookCaller::Blue) || !usesPickCap(GapCaller::Den) || askDeathBook(BookCaller::Blue, false))
    {
        fail("blue hunt reads the book or lost the level cap");
        ++failed;
    }
    // Item 3. A booked placeholder is still the mob that pops the NM.
    if (!farmKillsBookedPlaceholder(true) || !farmKillsBookedPlaceholder(false))
    {
        fail("booked placeholder stopped the NM farm");
        ++failed;
    }
    if (readsDeathBook(BookCaller::Seeking) || !usesPickCap(GapCaller::Seeking))
    {
        fail("seeking reads the book or lost the level cap");
        ++failed;
    }

    // Item 4. 16ad477 folded both names and walked the book twice per mob, including a bot
    // with no rows. An empty book does neither. One mob is one walk, and a repeated raw
    // name is folded once.
    bots::SoloDeaths indexed(2);
    if (indexed.holds(1) || indexed.rowsFor(1) != 0)
    {
        fail("empty book holds a bot");
        ++failed;
    }
    indexed.remember(1, 4, "Bee", t0);
    indexed.remember(1, 4, "Bee", t0 + std::chrono::minutes(1));
    if (!indexed.holds(1) || indexed.rowsFor(1) != 1 || indexed.size() != 1)
    {
        fail("refresh duplicated a row");
        ++failed;
    }
    indexed.remember(1, 4, "Ant", t0 + std::chrono::minutes(1));
    if (indexed.rowsFor(1) != 2)
    {
        fail("second name was not counted");
        ++failed;
    }
    indexed.remember(2, 4, "Cat", t0 + std::chrono::minutes(1) + bots::kSoloDeathFor);
    if (indexed.holds(1) || indexed.rowsFor(1) != 0 || !indexed.holds(2) || indexed.rowsFor(2) != 1)
    {
        fail("holds stayed after the only rows expired");
        ++failed;
    }
    bots::SoloDeaths tiny(1);
    tiny.remember(1, 1, "a", t0);
    tiny.remember(2, 1, "b", t0);
    if (tiny.holds(1) || !tiny.holds(2))
    {
        fail("holds kept an evicted bot");
        ++failed;
    }

    bots::soloDeathBook().remember(42, 9, "Onyx Quadav", t0);
    bots::DeathLook look;
    look.on   = true;
    look.bot  = 42;
    look.tick = t0;
    bots::soloLookup() = {};
    if (!nameAvoided(look, 9, "Rock Lizard", "Onyx_Quadav") || bots::soloLookup().norms != 2 || bots::soloLookup().scans != 1)
    {
        fail("script name took two book walks");
        ++failed;
    }
    bots::soloLookup() = {};
    if (nameAvoided(look, 9, "Adamantoise", "Adamantoise") || bots::soloLookup().norms != 1 || bots::soloLookup().scans != 1)
    {
        fail("same name was folded twice");
        ++failed;
    }
    bots::soloLookup() = {};
    if (nameAvoided(look, 9, "Onyx Quadav", "Onyx_Quadav") != true || bots::soloLookup().scans != 1)
    {
        fail("folded pair was walked twice");
        ++failed;
    }
    bots::DeathLook empty;
    empty.on   = true;
    empty.bot  = 4242;
    empty.tick = t0;
    bots::soloLookup() = {};
    if (nameAvoided(empty, 9, "Onyx Quadav", "Onyx_Quadav") || bots::soloLookup().norms != 0 || bots::soloLookup().scans != 0)
    {
        fail("empty book still folded names");
        ++failed;
    }
    bots::soloDeathBook().remember(78, 3, "Ant", t0 + bots::kSoloDeathFor);
    bots::DeathLook gone;
    gone.on   = true;
    gone.bot  = 7;
    gone.tick = t0 + bots::kSoloDeathFor;
    bots::soloLookup() = {};
    if (bots::soloDeathBook().holds(7) || nameAvoided(gone, 108, "Onyx Quadav", "Onyx_Quadav") || bots::soloLookup().norms != 0)
    {
        fail("expired bot still walked the book");
        ++failed;
    }

    // Item 4. 2dfadcf copied two strings per mob into the cluster list even with the
    // switch off, where nothing read them. The list is positions on every path.
    if (copyClusterNames(false, false) || copyClusterNames(false, true) || copyClusterNames(true, false) || copyClusterNames(true, true))
    {
        fail("cluster list copied names");
        ++failed;
    }
    // Item 5. One fold per mob. The live pick asks once. huntCamp's soloMob already
    // asked, and the cluster does not ask again. 2dfadcf walked the book twice.
    if (foldsPerMob(true, true) != 1 || foldsPerMob(true, false) != 0 || foldsPerMob(false, true) != 0 || foldsPerMob(false, false) != 0)
    {
        fail("names were not folded once");
        ++failed;
    }
    if (!askDeathBook(BookCaller::LivePick, false) || askDeathBook(BookCaller::LivePick, true) ||
        !askDeathBook(BookCaller::SoloCluster, false) || askDeathBook(BookCaller::SoloCluster, true))
    {
        fail("solo hunt asked the book twice or not at all");
        ++failed;
    }
    if (askDeathBook(BookCaller::FarmStart, false) || askDeathBook(BookCaller::FarmHunt, false) || askDeathBook(BookCaller::Blue, false) ||
        askDeathBook(BookCaller::Seeking, false) || askDeathBook(BookCaller::CanFarm, false))
    {
        fail("book asked outside the solo hunt");
        ++failed;
    }

    // Item 6. Killer resolved (a Goblin) while the battle target is still the Quadav.
    // Only the Goblin is booked. 2dfadcf booked both, and the Quadav camp went empty.
    using bots::DeathSource;
    if (!noteDeathSource(DeathSource::Killer, true, true) || noteDeathSource(DeathSource::Battle, true, true) ||
        noteDeathSource(DeathSource::Solo, true, true) || noteDeathSource(DeathSource::Hot, true, true) ||
        noteDeathSource(DeathSource::Focus, true, false))
    {
        fail("battle target booked beside the killer");
        ++failed;
    }
    if (noteDeathSource(DeathSource::Killer, false, false) || !noteDeathSource(DeathSource::Battle, false, false) ||
        !noteDeathSource(DeathSource::Solo, false, false) || !noteDeathSource(DeathSource::Hot, false, false))
    {
        fail("fallback names dropped when no killer resolved");
        ++failed;
    }
    if (noteDeathSource(DeathSource::Focus, false, true) || !noteDeathSource(DeathSource::Focus, false, false))
    {
        fail("focus was not the last fallback");
        ++failed;
    }
    // remember() says whether a row was written, so a blank name is not "found"
    // and the focus fallback still runs.
    {
        const auto tr = std::chrono::steady_clock::now();
        if (bots::soloDeathBook().remember(91, 5, "", tr) || bots::soloDeathBook().remember(0, 5, "Goblin Thug", tr) ||
            !bots::soloDeathBook().remember(91, 5, "Goblin Thug", tr))
        {
            fail("remember result wrong");
            ++failed;
        }
        const bots::DeathLook goblin{ true, 91, tr };
        if (!nameAvoided(goblin, 5, "Goblin_Thug", "Goblin Thug") || nameAvoided(goblin, 5, "Onyx Quadav", "Onyx_Quadav"))
        {
            fail("killer-only booking wrong");
            ++failed;
        }
    }

    // The engage-point guard (S414R). sync41.4 logged "engages Onyx Quadav (lv 14, Tough) pick" for
    // L10 bots: a focus that no capped picker chose (a party's +1/+3 pick the party breaking left in
    // place) reached the fight. On, unpartied, unordered, the bot's own focus, not yet on the bot:
    // Tough and above are refused, Even Match and below are not.
    {
        const auto con = [](const SoloCon c) { return static_cast<std::uint8_t>(c); };
        bots::ToughPickFacts pick;
        pick.safe  = true;
        pick.focus = true;
        bool ok    = true;
        for (const auto c : { SoloCon::TooWeak, SoloCon::IncrediblyEasyPrey, SoloCon::EasyPrey, SoloCon::DecentChallenge, SoloCon::EvenMatch })
        {
            pick.con = con(c);
            ok       = ok && !bots::refuseToughPick(pick);
        }
        for (const auto c : { SoloCon::Tough, SoloCon::VeryTough, SoloCon::IncrediblyTough })
        {
            pick.con = con(c);
            ok       = ok && bots::refuseToughPick(pick);
        }
        // Each exemption alone keeps an Incredibly Tough fight (Genienne's Old Quadav).
        pick.con       = con(SoloCon::IncrediblyTough);
        const auto off = [&](bool bots::ToughPickFacts::*field, const bool value)
        {
            auto f   = pick;
            f.*field = value;
            return !bots::refuseToughPick(f);
        };
        ok = ok && off(&bots::ToughPickFacts::safe, false) && off(&bots::ToughPickFacts::party, true) && off(&bots::ToughPickFacts::ordered, true) &&
             off(&bots::ToughPickFacts::focus, false) && off(&bots::ToughPickFacts::onBot, true) && off(&bots::ToughPickFacts::helping, true) &&
             off(&bots::ToughPickFacts::scripted, true) && off(&bots::ToughPickFacts::company, true) && off(&bots::ToughPickFacts::farm, true);
        // The switch off refuses nothing, at any con, with any facts: a2a7dc7 had no guard.
        auto offAll = pick;
        offAll.safe = false;
        for (std::uint8_t c = 0; c <= con(SoloCon::IncrediblyTough); ++c)
        {
            offAll.con = c;
            ok         = ok && !bots::refuseToughPick(offAll);
        }
        // The guard and the pick gate agree on the line: what preyPickOk lets an unpartied hunt take,
        // the guard keeps, and what it refuses, the guard refuses.
        for (std::uint8_t c = 0; c <= con(SoloCon::IncrediblyTough); ++c)
        {
            pick.con = c;
            ok       = ok && (bots::refuseToughPick(pick) == !preyPickOk(true, false, false, c, false, false));
        }
        if (!ok)
        {
            fail("engage guard decision wrong");
            ++failed;
        }
    }

    // S4141R: the engage point. The line's label and the check read one set of facts. A fight the
    // line calls a "pick" at Tough or worse is refused, or the line names the exemption that kept it.
    {
        using bots::EngageKept;
        const auto con = [](const SoloCon c) { return static_cast<std::uint8_t>(c); };
        bool       ok  = true;
        // The label rule is 54082621's: chosen (focus or order) is a pick even once the mob turned on
        // the bot; a mob on the bot it did not choose is aggro; anything else is a pick.
        ok = ok && std::string(bots::engageLabel(true, true)) == "pick" && std::string(bots::engageLabel(true, false)) == "pick" &&
             std::string(bots::engageLabel(false, true)) == "aggro" && std::string(bots::engageLabel(false, false)) == "pick";

        // A fresh unpartied pick (focus, not on the bot) at every con: Tough, Very Tough and
        // Incredibly Tough are refused at the engage point, so no "engages ... pick" line is printed.
        bots::ToughPickFacts fresh;
        fresh.safe  = true;
        fresh.focus = true;
        for (std::uint8_t c = 0; c <= con(SoloCon::IncrediblyTough); ++c)
        {
            fresh.con        = c;
            const bool tough = c >= con(SoloCon::Tough);
            ok               = ok && (bots::toughPickKept(fresh) == (tough ? EngageKept::Refused : EngageKept::Weak));
            ok               = ok && bots::refuseToughPick(fresh) == tough;
            // A refused pick has no note (no line); a kept easy pick has none either.
            ok = ok && std::string(bots::engageKeptNote(fresh, "pick")).empty();
        }

        // Each exemption keeps an Incredibly Tough pick, and the line names it.
        fresh.con             = con(SoloCon::IncrediblyTough);
        const auto keptAs     = [&](bool bots::ToughPickFacts::*field, const bool value, const EngageKept want, const char* note)
        {
            auto f   = fresh;
            f.*field = value;
            return bots::toughPickKept(f) == want && !bots::refuseToughPick(f) && std::string(bots::engageKeptNote(f, "pick")) == note;
        };
        ok = ok && keptAs(&bots::ToughPickFacts::ordered, true, EngageKept::Ordered, "ordered");
        ok = ok && keptAs(&bots::ToughPickFacts::focus, false, EngageKept::NotChosen, "not chosen");
        ok = ok && keptAs(&bots::ToughPickFacts::onBot, true, EngageKept::OnBot, "on the bot");
        ok = ok && keptAs(&bots::ToughPickFacts::helping, true, EngageKept::Helping, "help");
        ok = ok && keptAs(&bots::ToughPickFacts::scripted, true, EngageKept::Scripted, "mission");
        ok = ok && keptAs(&bots::ToughPickFacts::company, true, EngageKept::Company, "company");
        ok = ok && keptAs(&bots::ToughPickFacts::farm, true, EngageKept::Farm, "farm");
        // Switch off and a party: kept, and the line has no note (54082621's line, a party is not this line).
        ok = ok && keptAs(&bots::ToughPickFacts::safe, false, EngageKept::Off, "");
        ok = ok && keptAs(&bots::ToughPickFacts::party, true, EngageKept::Party, "");
        // An aggro line has no note.
        {
            auto f  = fresh;
            f.onBot = true;
            ok      = ok && std::string(bots::engageKeptNote(f, "aggro")).empty();
        }

        // Scripted: a battlefield, an hourglass, a mission trip's own fight (farm/NM/slay or
        // battlefield leg), and a job, subjob or limit-break trip. A nation trip on a walk or follow
        // leg is not a scripted fight: 54082621 kept any fight while bot.mission was merely set.
        using bots::ScriptFacts;
        using bots::scriptedFight;
        ok = ok && !scriptedFight(ScriptFacts{});
        ok = ok && scriptedFight(ScriptFacts{ true, false, false, false, false });
        ok = ok && scriptedFight(ScriptFacts{ false, true, false, false, false });
        ok = ok && scriptedFight(ScriptFacts{ false, false, true, true, false });
        ok = ok && scriptedFight(ScriptFacts{ false, false, true, false, true });
        ok = ok && !scriptedFight(ScriptFacts{ false, false, true, false, false });
        // Without a trip, the trip's flags mean nothing.
        ok = ok && !scriptedFight(ScriptFacts{ false, false, false, true, true });
        // The walk-leg trip with a Tough focus is refused at the engage point.
        {
            auto f     = fresh;
            f.scripted = scriptedFight(ScriptFacts{ false, false, true, false, false });
            ok         = ok && bots::refuseToughPick(f);
        }
        // S4142R: a mission farm leg (Kind::Farm, act Farm) kills ordinary drop mobs. Not scripted:
        // an unpartied Tough-or-worse farm mob is refused (Onyx Quadav lv14 for an L10 on Bastok 1-3).
        {
            const ScriptFacts farmLeg{ false, false, true, true, false, true };
            ok = ok && !scriptedFight(farmLeg);
            for (const auto con : { SoloCon::Tough, SoloCon::VeryTough, SoloCon::IncrediblyTough })
            {
                auto f     = fresh;
                f.con      = static_cast<std::uint8_t>(con);
                f.scripted = scriptedFight(farmLeg);
                // The farm exemption does not take it over: the focus is the mission's, not Activity::Farm's.
                f.farm = bots::activityFarmKeeps(true, true);
                ok     = ok && bots::refuseToughPick(f) && bots::toughPickKept(f) == EngageKept::Refused;
            }
            // Even Match on the same leg is kept, and the line has no note.
            {
                auto f     = fresh;
                f.con      = static_cast<std::uint8_t>(SoloCon::EvenMatch);
                f.scripted = scriptedFight(farmLeg);
                ok         = ok && !bots::refuseToughPick(f) && std::string(bots::engageKeptNote(f, "pick")).empty();
            }
            // In a party the same farm mob is kept (party is read before the mission).
            {
                auto f     = fresh;
                f.party    = true;
                f.scripted = scriptedFight(farmLeg);
                ok         = ok && !bots::refuseToughPick(f);
            }
            // Kept: a mission NM (walkNm, Kind::Nm: act Farm, not a farm leg) such as Warchief Vatgit,
            // a slay leg, a battlefield leg (act Bcnm), a battlefield, an hourglass, and a runner's farm.
            const ScriptFacts nmLeg{ false, false, true, true, false, false };
            const ScriptFacts bcnmLeg{ false, false, true, true, false, false };
            const ScriptFacts runnerFarm{ false, false, true, true, true, true };
            const ScriptFacts inBattlefield{ true, false, true, true, false, true };
            const ScriptFacts hourglass{ false, true, false, false, false, false };
            for (const auto& keep : { nmLeg, bcnmLeg, runnerFarm, inBattlefield, hourglass })
            {
                auto f     = fresh;
                f.con      = static_cast<std::uint8_t>(SoloCon::IncrediblyTough);
                f.scripted = scriptedFight(keep);
                ok         = ok && !bots::refuseToughPick(f) && std::string(bots::engageKeptNote(f, "pick")) == "mission";
            }
            // Activity::Farm outside a mission farm leg keeps its exemption.
            ok = ok && bots::activityFarmKeeps(true, false) && !bots::activityFarmKeeps(false, false);
        }
        // The farm leg's picker cap and what it does with the lookup.
        {
            using bots::MissionFarmPick;
            // Capped: switch on, unpartied, not a runner. Off, a party, or a runner: no cap.
            ok = ok && bots::missionFarmCapped(true, false, false);
            ok = ok && !bots::missionFarmCapped(false, false, false);
            ok = ok && !bots::missionFarmCapped(true, true, false);
            ok = ok && !bots::missionFarmCapped(true, false, true);
            // Capped: Even Match and easier only. Not capped: every con (the pick before the cap).
            for (std::uint8_t c = 0; c <= static_cast<std::uint8_t>(SoloCon::IncrediblyTough); ++c)
            {
                ok = ok && bots::missionFarmConOk(false, c);
                ok = ok && bots::missionFarmConOk(true, c) == (c <= static_cast<std::uint8_t>(SoloCon::EvenMatch));
            }
            ok = ok && bots::missionFarmPick(true, true) == MissionFarmPick::Found;
            ok = ok && bots::missionFarmPick(false, false) == MissionFarmPick::NoSource;
            ok = ok && bots::missionFarmPick(false, true) == MissionFarmPick::TooHardSolo;
            // "mission farm too hard solo: <mob>" once per bot and mob.
            std::string said;
            ok = ok && bots::missionFarmHardSayDue(said, "Onyx Quadav");
            ok = ok && !bots::missionFarmHardSayDue(said, "Onyx Quadav");
            ok = ok && bots::missionFarmHardSayDue(said, "Amethyst Quadav");
        }
        if (!ok)
        {
            fail("engage point decision wrong");
            ++failed;
        }
    }

    // S415 R1: the NM gate and the NM danger book.
    {
        using bots::notoriousRefused;
        bool ok = notoriousRefused(true, false, false, false, true);
        ok = ok && !notoriousRefused(false, false, false, false, true); // switch off: as before
        ok = ok && !notoriousRefused(true, true, false, false, true);  // a party
        ok = ok && !notoriousRefused(true, false, true, false, true);  // an attack order for this mob
        ok = ok && !notoriousRefused(true, false, false, true, true);  // a farm that named the NM
        ok = ok && !notoriousRefused(true, false, false, false, false); // a normal mob
        if (!ok)
        {
            fail("notoriousRefused");
            ++failed;
        }
        bots::NmDanger book(2);
        const auto t0 = std::chrono::steady_clock::time_point{} + std::chrono::hours(1);
        book.remember(140, -188.0f, 45.0f, t0);
        ok = book.near(140, -170.0f, 60.0f, t0);                                     // 23 yalms away
        ok = ok && !book.near(140, -100.0f, 45.0f, t0);                              // 88 away
        ok = ok && !book.near(141, -188.0f, 45.0f, t0);                              // another zone
        ok = ok && !book.near(140, -188.0f, 45.0f, t0 + bots::kNmDangerFor);         // expired
        book.remember(140, -180.0f, 40.0f, t0 + std::chrono::minutes(20));            // same spot: renewed, not a new row
        ok = ok && book.size() == 1 && book.near(140, -188.0f, 45.0f, t0 + std::chrono::minutes(40));
        book.remember(1, 0.0f, 0.0f, t0);
        book.remember(2, 0.0f, 0.0f, t0);                                            // cap 2: oldest row drops
        ok = ok && book.size() == 2 && !book.near(140, -180.0f, 40.0f, t0);
        if (!ok)
        {
            fail("NmDanger");
            ++failed;
        }
    }

    // S415 R2: the capped mission farm leg passes over a linking camp, an NM's beat, or a higher aggro beside it;
    // an unpartied nation-mission battlefield needs its solo floor.
    {
        using bots::FarmSpotFacts;
        using bots::FarmSpotRisk;
        using bots::missionFarmRisk;
        using bots::SoloCon;
        const auto even = static_cast<std::uint8_t>(SoloCon::EvenMatch);
        const auto weak = static_cast<std::uint8_t>(SoloCon::TooWeak);
        const auto tough = static_cast<std::uint8_t>(SoloCon::Tough);
        bool ok = missionFarmRisk(FarmSpotFacts{ true, even, false, false, false }) == FarmSpotRisk::Ok;
        ok = ok && missionFarmRisk(FarmSpotFacts{ true, tough, false, false, false }) == FarmSpotRisk::TooHard; // Onyx at L10
        ok = ok && missionFarmRisk(FarmSpotFacts{ true, even, false, true, false }) == FarmSpotRisk::Links;    // Amber in its camp
        ok = ok && missionFarmRisk(FarmSpotFacts{ true, weak, false, true, false }) == FarmSpotRisk::Links;    // even a Too Weak camp
        ok = ok && missionFarmRisk(FarmSpotFacts{ true, even, true, true, false }) == FarmSpotRisk::NmNear;    // Qu'Vho's beat first
        ok = ok && missionFarmRisk(FarmSpotFacts{ true, even, false, false, true }) == FarmSpotRisk::AggroNear;
        ok = ok && missionFarmRisk(FarmSpotFacts{ true, tough, true, true, true }) == FarmSpotRisk::TooHard;   // the con cap is read first
        ok = ok && missionFarmRisk(FarmSpotFacts{ false, tough, true, true, true }) == FarmSpotRisk::Ok;       // not capped: as before
        ok = ok && std::string(bots::farmSpotRiskNote(FarmSpotRisk::TooHard)) == " (con)"; // S415 R4 C
        ok = ok && std::string(bots::farmSpotRiskNote(FarmSpotRisk::Ok)).empty();
        ok = ok && std::string(bots::farmSpotRiskNote(FarmSpotRisk::Links)) == " (links)";
        ok = ok && std::string(bots::farmSpotRiskNote(FarmSpotRisk::NmNear)) == " (NM near)";
        ok = ok && std::string(bots::farmSpotRiskNote(FarmSpotRisk::AggroNear)) == " (aggro near)";
        // S415 R4 B: the live solo pick asks linkBeside of every unpartied bot (switch on, not an ordered mob);
        // the item farm passes over an NM's beat, a linking camp, or a higher aggressive mob beside the dropper.
        using bots::soloLinkRefused;
        ok = ok && soloLinkRefused(false, false, true, false, false);  // a WAR alone in Palborough
        ok = ok && !soloLinkRefused(false, false, false, false, false); // switch off: the old rule
        ok = ok && !soloLinkRefused(false, false, true, true, false);   // a party
        ok = ok && !soloLinkRefused(false, false, true, false, true);   // an ordered mob
        ok = ok && soloLinkRefused(true, false, false, true, true) && soloLinkRefused(false, true, false, false, false); // the old rule stays
        using bots::soloFarmRisk;
        ok = ok && soloFarmRisk(true, false, false, false, true, false) == FarmSpotRisk::Links;  // Amber in its camp
        ok = ok && soloFarmRisk(true, false, false, true, true, true) == FarmSpotRisk::NmNear;   // Qu'Vho's beat first
        ok = ok && soloFarmRisk(true, false, false, false, false, true) == FarmSpotRisk::AggroNear;
        ok = ok && soloFarmRisk(true, false, false, false, false, false) == FarmSpotRisk::Ok;
        ok = ok && soloFarmRisk(false, false, false, true, true, true) == FarmSpotRisk::Ok;      // switch off
        ok = ok && soloFarmRisk(true, true, false, true, true, true) == FarmSpotRisk::Ok;       // a party
        ok = ok && soloFarmRisk(true, false, true, true, true, true) == FarmSpotRisk::Ok;       // an NM camp row: its own rules
        using bots::soloBattlefieldFloor;
        using bots::soloBattlefieldRefused;
        ok = ok && soloBattlefieldFloor(32, 140) == 15; // save the children
        ok = ok && soloBattlefieldFloor(64, 144) == 40 && soloBattlefieldFloor(0, 139) == 40 && soloBattlefieldFloor(96, 146) == 40;
        ok = ok && soloBattlefieldFloor(160, 165) == 75 && soloBattlefieldFloor(512, 206) == 75;
        ok = ok && soloBattlefieldFloor(32, 139) == 0; // another arena's id 32 is not Ghelsba's
        ok = ok && soloBattlefieldRefused(true, false, false, 9, 15);
        ok = ok && !soloBattlefieldRefused(true, false, false, 15, 15); // at the floor
        ok = ok && !soloBattlefieldRefused(false, false, false, 9, 15); // switch off
        ok = ok && !soloBattlefieldRefused(true, true, false, 9, 15);   // a party
        ok = ok && !soloBattlefieldRefused(true, false, true, 9, 15);   // a job, subjob or limit-break runner
        ok = ok && !soloBattlefieldRefused(true, false, false, 9, 0);   // no floor
        if (!ok)
        {
            fail("mission farm risk / battlefield floor");
            ++failed;
        }
    }

    // S415 R10: Warchief Vatgit lv16 (a nation mission's NM leg) killed three unpartied bots, kept as "(kept: mission)".
    // An unpartied, unordered nation-mission fight at Incredibly Tough is refused (walkHunt and the engage check);
    // Tough / Very Tough mission fights, a battlefield, an hourglass, a runner, an order, a party and the switch off keep it.
    {
        using bots::EngageKept;
        using bots::missionFightRefused;
        const auto con = [](const SoloCon c) { return static_cast<std::uint8_t>(c); };
        bool       ok  = true;
        ok = ok && missionFightRefused(true, false, false, false, con(SoloCon::IncrediblyTough));
        ok = ok && !missionFightRefused(true, false, false, false, con(SoloCon::VeryTough));
        ok = ok && !missionFightRefused(true, false, false, false, con(SoloCon::Tough));
        ok = ok && !missionFightRefused(false, false, false, false, con(SoloCon::IncrediblyTough)); // switch off
        ok = ok && !missionFightRefused(true, true, false, false, con(SoloCon::IncrediblyTough));  // a party
        ok = ok && !missionFightRefused(true, false, true, false, con(SoloCon::IncrediblyTough));  // a runner
        ok = ok && !missionFightRefused(true, false, false, true, con(SoloCon::IncrediblyTough));  // ordered at it
        bots::ToughPickFacts trip;
        trip.safe      = true;
        trip.focus     = true;
        trip.scripted  = true;
        trip.tripOwned = true;
        trip.con       = con(SoloCon::IncrediblyTough);
        ok = ok && bots::toughPickKept(trip) == EngageKept::Refused;
        trip.con = con(SoloCon::VeryTough);
        ok = ok && bots::toughPickKept(trip) == EngageKept::Scripted && std::string(bots::engageKeptNote(trip, "pick")) == "mission";
        auto subjob         = trip;
        subjob.subjobErrand = true;
        ok = ok && bots::toughPickKept(subjob) == EngageKept::Scripted && std::string(bots::engageKeptNote(subjob, "pick")) == "subjob errand";
        // A battlefield / hourglass / runner (scripted, not trip-owned) keeps IT as before.
        auto field      = trip;
        field.tripOwned = false;
        field.con       = con(SoloCon::IncrediblyTough);
        ok = ok && bots::toughPickKept(field) == EngageKept::Scripted;
        // Company (a real player) still keeps the mission's IT fight; an order and a party return earlier.
        auto company    = trip;
        company.con     = con(SoloCon::IncrediblyTough);
        company.company = true;
        ok = ok && bots::toughPickKept(company) == EngageKept::Company;
        auto ordered    = trip;
        ordered.con     = con(SoloCon::IncrediblyTough);
        ordered.ordered = true;
        ok = ok && bots::toughPickKept(ordered) == EngageKept::Ordered;
        auto off = trip;
        off.con  = con(SoloCon::IncrediblyTough);
        off.safe = false;
        ok = ok && bots::toughPickKept(off) == EngageKept::Off;
        if (!ok)
        {
            fail("mission IT fight refusal");
            ++failed;
        }
    }

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
