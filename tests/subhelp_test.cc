// Helper choice, batching, the 3 minute window, the 30 minute and 2 hour clocks, switch off.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/subhelp_test.cc -o /tmp/grok-subhelp-t && /tmp/grok-subhelp-t

#include "bot_subhelp.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace
{

auto failed(int& n, const std::string& why) -> void
{
    std::cerr << "FAIL " << why << "\n";
    ++n;
}

auto card(const std::uint32_t id, const char* name, const int level) -> bots::subhelp::Card
{
    bots::subhelp::Card row;
    row.id    = id;
    row.name  = name;
    row.level = level;
    return row;
}

auto needy(const std::uint32_t id, const char* name, const std::uint16_t item, const std::uint16_t zone) -> bots::subhelp::Needy
{
    bots::subhelp::Needy row;
    row.id           = id;
    row.name         = name;
    row.item         = item;
    row.zone         = zone;
    row.windowClosed = true;
    return row;
}

} // namespace

int main()
{
    using bots::subhelp::Choice;
    using bots::subhelp::Clock;
    using bots::subhelp::GiveUp;
    using bots::subhelp::Window;
    int failedN = 0;

    if (bots::subhelp::onlineWant(0) != 1 || bots::subhelp::onlineWant(2) != 2 || bots::subhelp::onlineWant(99) != 8)
    {
        failed(failedN, "online clamp");
    }

    auto high       = card(1, "Ann", 75);
    auto mid        = card(2, "Bea", 40);
    auto low        = card(3, "Cara", 12);
    auto sage       = high;
    sage.sage       = true;
    sage.id         = 4;
    sage.name       = "Dee";
    auto crafter    = high;
    crafter.crafter = true;
    crafter.id      = 5;
    crafter.name    = "Eve";
    auto key        = high;
    key.key         = true;
    key.id          = 6;
    key.name        = "Fay";
    auto cohort     = high;
    cohort.cohort   = 2;
    cohort.id       = 7;
    cohort.name     = "Gia";
    auto filler     = high;
    filler.filler   = true;
    filler.id       = 8;
    filler.name     = "Hana";
    auto citizen    = high;
    citizen.citizen = true;
    citizen.id      = 9;
    citizen.name    = "Ivy";
    auto zero       = card(0, "Jen", 75);

    if (!bots::subhelp::cardEligible(high) || !bots::subhelp::cardEligible(low))
    {
        failed(failedN, "plain cards");
    }
    if (bots::subhelp::cardEligible(sage) || bots::subhelp::cardEligible(crafter) || bots::subhelp::cardEligible(key) || bots::subhelp::cardEligible(cohort) ||
        bots::subhelp::cardEligible(filler) || bots::subhelp::cardEligible(citizen) || bots::subhelp::cardEligible(zero))
    {
        failed(failedN, "reserved cards");
    }

    const std::vector<bots::subhelp::Card> rows    = { low, mid, high, sage };
    auto                                   flagged = bots::subhelp::flagCards(rows, 2);
    if (flagged.stamp.size() != 2 || flagged.stamp[0] != 1 || flagged.stamp[1] != 2 || flagged.kept != 0)
    {
        failed(failedN, "highest level first");
    }

    auto kept       = rows;
    kept[0].flagged = true;
    kept[1].flagged = true;
    kept[2].flagged = true;
    flagged         = bots::subhelp::flagCards(kept, 2);
    if (flagged.kept != 2 || !flagged.stamp.empty() || flagged.release.size() != 1 || flagged.release[0] != 3)
    {
        failed(failedN, "release the lowest flagged");
    }

    Choice busy;
    busy.id   = 1;
    busy.name = "Ann";
    busy.free = false;
    Choice real;
    real.id        = 2;
    real.name      = "Bea";
    real.free      = true;
    real.realParty = true;
    Choice dead;
    dead.id   = 3;
    dead.name = "Cara";
    dead.free = true;
    dead.dead = true;
    Choice zed;
    zed.id    = 5;
    zed.name  = "Zed";
    zed.free  = true;
    zed.ready = true;
    Choice amy;
    amy.id            = 4;
    amy.name          = "Amy";
    amy.free          = true;
    amy.ready         = true;
    Choice cold;
    cold.id   = 6;
    cold.name = "Ada";
    cold.free = true;
    const auto picked = bots::subhelp::pickHelper({ busy, real, dead, zed, amy, cold });
    if (!picked || *picked != 4)
    {
        failed(failedN, "free helper is the lowest name");
    }
    if (bots::subhelp::pickHelper({ busy, real, dead, cold }))
    {
        failed(failedN, "no free helper");
    }

    const auto skull     = static_cast<std::uint16_t>(538);
    const auto worm      = static_cast<std::uint16_t>(541);
    auto       a         = needy(10, "Mia", skull, 103);
    auto       b         = needy(11, "Ned", skull, 103);
    auto       c         = needy(12, "Ora", skull, 103);
    auto       d         = needy(13, "Pia", skull, 103);
    auto       e         = needy(14, "Quin", skull, 103);
    auto       f         = needy(15, "Rex", skull, 103);
    auto       other     = needy(16, "Sue", worm, 103);
    auto       zone      = needy(17, "Tia", skull, 118);
    auto       camp      = needy(18, "Uma", skull, 103);
    camp.campParty       = true;
    auto realRow         = needy(19, "Val", skull, 103);
    realRow.realParty    = true;
    auto yesRow          = needy(20, "Wes", skull, 103);
    yesRow.playerYes     = true;
    auto waiting         = needy(21, "Xia", skull, 103);
    waiting.windowClosed = false;

    const std::vector<bots::subhelp::Needy> batch = { f, e, d, c, b, a, other, zone, camp, realRow, yesRow, waiting };
    const auto                              first = bots::subhelp::batchOf(batch, skull, 103, 0);
    if (first.size() != 5 || first[0] != 10 || first[1] != 11 || first[2] != 12 || first[3] != 13 || first[4] != 14)
    {
        failed(failedN, "batch cap 5, same item and zone, by name");
    }
    const auto later = bots::subhelp::batchOf(batch, skull, 103, 4);
    if (later.size() != 1 || later[0] != 10)
    {
        failed(failedN, "later join fills the remaining seat");
    }
    if (!bots::subhelp::batchOf(batch, skull, 103, 5).empty())
    {
        failed(failedN, "full party takes nobody");
    }
    if (!bots::subhelp::mayTake(a) || bots::subhelp::mayTake(camp) || bots::subhelp::mayTake(realRow) || bots::subhelp::mayTake(yesRow) || bots::subhelp::mayTake(waiting))
    {
        failed(failedN, "may take");
    }

    if (bots::subhelp::windowOf(true, 10) != Window::Yes || bots::subhelp::windowOf(false, 179) != Window::Open || bots::subhelp::windowOf(false, 180) != Window::ClosedNo)
    {
        failed(failedN, "3 minute window");
    }
    if (bots::subhelp::helpersMayAnswer(Window::Open, true) || bots::subhelp::helpersMayAnswer(Window::Yes, true) || !bots::subhelp::helpersMayAnswer(Window::ClosedNo, true))
    {
        failed(failedN, "helpers wait out the window");
    }
    if (bots::subhelp::helpersMayAnswer(Window::ClosedNo, false) || bots::subhelp::mayShout(false, false, false))
    {
        failed(failedN, "switch off does not shout or answer");
    }
    if (!bots::subhelp::levelFirstInstead(false, true, Window::ClosedNo) || !bots::subhelp::levelFirstInstead(true, false, Window::ClosedNo))
    {
        failed(failedN, "switch off or no helper is level first");
    }
    if (bots::subhelp::levelFirstInstead(true, true, Window::ClosedNo) || bots::subhelp::levelFirstInstead(false, false, Window::Yes) || bots::subhelp::levelFirstInstead(false, false, Window::Open))
    {
        failed(failedN, "a free helper, or a window still open, is not level first");
    }

    if (!bots::subhelp::mayShout(true, false, false) || bots::subhelp::mayShout(true, true, false) || bots::subhelp::mayShout(true, false, true))
    {
        failed(failedN, "one shout per step and one open shout per zone");
    }
    const auto lineA = bots::subhelp::shoutLine(1, skull, "Magicked Skull");
    const auto lineB = bots::subhelp::shoutLine(2, skull, "Magicked Skull");
    if (lineA == lineB || lineA.find("Magicked Skull") == std::string::npos)
    {
        failed(failedN, "shout lines vary and name the item");
    }
    if (bots::subhelp::answerLine() != "I can help, sending an invite.")
    {
        failed(failedN, "answer line");
    }

    if (bots::subhelp::clockOf(10, 29, false) != Clock::Run || bots::subhelp::clockOf(10, 30, false) != Clock::NoKill)
    {
        failed(failedN, "30 min with nothing to kill");
    }
    if (bots::subhelp::clockOf(10, 30, true) != Clock::Run)
    {
        failed(failedN, "night wait does not count as nothing to kill");
    }
    if (bots::subhelp::clockOf(120, 0, true) != Clock::TwoHours || bots::subhelp::clockOf(119, 0, false) != Clock::Run)
    {
        failed(failedN, "2 hour job");
    }
    if (bots::subhelp::clockOf(10, 30, false, true) != Clock::Run || bots::subhelp::clockOf(10, 30, false, false) != Clock::NoKill)
    {
        failed(failedN, "a pending respawn does not count as nothing to kill");
    }
    if (bots::subhelp::clockOf(120, 0, false, true) != Clock::TwoHours)
    {
        failed(failedN, "2 hours still ends a job that is waiting on a respawn");
    }
    if (!bots::subhelp::retakeBlocked(0, true, false) || !bots::subhelp::retakeBlocked(29, true, false) || bots::subhelp::retakeBlocked(30, true, false))
    {
        failed(failedN, "same helper does not retake the same job for 30 min");
    }
    if (bots::subhelp::retakeBlocked(0, false, false) || bots::subhelp::retakeBlocked(0, true, true))
    {
        failed(failedN, "a different job, or a real player asking, is not a retake");
    }
    if (std::string(bots::subhelp::warpWhy(false)) != "not in zone" || std::string(bots::subhelp::warpWhy(true)) != "")
    {
        failed(failedN, "a warp is only logged when the helper is not in the zone");
    }
    if (std::string(bots::subhelp::giveUpText(GiveUp::NoKill)) != "nothing to kill for 30 min" || std::string(bots::subhelp::giveUpText(GiveUp::TwoHours)) != "2 hours")
    {
        failed(failedN, "give up text");
    }

    bots::subhelp::SpawnFacts unknown;
    if (bots::subhelp::spawnUp(skull, unknown, 12) || !bots::subhelp::spawnUp(skull, unknown, 20) || !bots::subhelp::spawnUp(skull, unknown, 3) || bots::subhelp::spawnUp(skull, unknown, 4))
    {
        failed(failedN, "unloaded magicked skull waits for night");
    }
    if (!bots::subhelp::spawnUp(worm, unknown, 12))
    {
        failed(failedN, "other items are not night-only when the spawn is unknown");
    }
    bots::subhelp::SpawnFacts night;
    night.known = true;
    night.night = true;
    if (bots::subhelp::spawnUp(skull, night, 12) || !bots::subhelp::spawnUp(skull, night, 23))
    {
        failed(failedN, "night flag");
    }
    bots::subhelp::SpawnFacts window;
    window.known   = true;
    window.window  = true;
    window.spawn   = 18;
    window.despawn = 6;
    if (!bots::subhelp::spawnUp(worm, window, 19) || bots::subhelp::spawnUp(worm, window, 10))
    {
        failed(failedN, "spawn window hours");
    }
    if (!bots::subhelp::hourInWindow(0, 20, 4) || bots::subhelp::hourInWindow(19, 20, 4))
    {
        failed(failedN, "window wraps past midnight");
    }

    using bots::subhelp::Seat;
    Seat full;
    full.id    = 1;
    full.name  = "Ann";
    full.needy = 5;
    full.onJob = true;
    Seat openSeat;
    openSeat.id    = 2;
    openSeat.name  = "Bea";
    openSeat.needy = 3;
    openSeat.onJob = true;
    Seat idle;
    idle.id    = 3;
    idle.name  = "Cara";
    idle.free  = true;
    idle.ready = true;
    Seat unready;
    unready.id   = 4;
    unready.name = "Ada";
    unready.free = true;
    const auto placed = bots::subhelp::assignBatches(batch, skull, 103, { full, openSeat, idle, unready });
    if (placed.size() != 2 || placed[0].helper != 2 || placed[0].ids.size() != 2 || placed[1].helper != 3 || placed[1].ids.size() != 4 ||
        placed[0].ids[0] != 10 || placed[1].ids[0] != 12)
    {
        failed(failedN, "batch across helpers skips a full job");
    }
    Seat onlyFull;
    onlyFull.id    = 1;
    onlyFull.name  = "Ann";
    onlyFull.needy = 5;
    onlyFull.onJob = true;
    if (!bots::subhelp::assignBatches(batch, skull, 103, { onlyFull }).empty())
    {
        failed(failedN, "a full job takes nobody when no helper is free");
    }

    if (bots::subhelp::resetIdle(true, true, false) || !bots::subhelp::resetIdle(true, false, false) || !bots::subhelp::resetIdle(false, false, true))
    {
        failed(failedN, "alive mob does not reset the no-kill clock");
    }
    if (bots::subhelp::resetIdle(false, true, false))
    {
        failed(failedN, "a spawn is not a kill");
    }
    if (!bots::subhelp::joinDue(10, false) || bots::subhelp::joinDue(10, true) || bots::subhelp::joinDue(9, false))
    {
        failed(failedN, "10 min with nobody joined");
    }

    if (!bots::subhelp::keepSpot(true, false, false, false) || !bots::subhelp::keepSpot(false, true, false, false) || !bots::subhelp::keepSpot(false, false, false, true))
    {
        failed(failedN, "spot stays while engaged, alive, or the drop is in the pool");
    }
    if (bots::subhelp::keepSpot(false, false, false, false) || bots::subhelp::keepSpot(false, true, true, false))
    {
        failed(failedN, "a dead or reserved mob can change the spot");
    }
    if (bots::subhelp::approachOf(true, true, false, false, false) != bots::subhelp::Approach::Stay)
    {
        failed(failedN, "already at the spawn");
    }
    if (bots::subhelp::approachOf(false, false, false, false, false) != bots::subhelp::Approach::Warp)
    {
        failed(failedN, "cross-zone arrival warps");
    }
    if (bots::subhelp::approachOf(true, false, false, false, false) != bots::subhelp::Approach::Walk)
    {
        failed(failedN, "in zone the helper walks");
    }
    if (bots::subhelp::approachOf(true, false, true, false, true) != bots::subhelp::Approach::Stay ||
        bots::subhelp::approachOf(true, false, false, true, true) != bots::subhelp::Approach::Stay)
    {
        failed(failedN, "no stuck warp while engaged or the drop is in the pool");
    }
    if (bots::subhelp::approachOf(true, false, false, false, true) != bots::subhelp::Approach::Wait || !bots::subhelp::walkStuck(120) || bots::subhelp::walkStuck(119))
    {
        failed(failedN, "an in-zone walk with nothing live waits");
    }
    if (bots::subhelp::approachOf(true, false, false, false, true, true) != bots::subhelp::Approach::Retarget)
    {
        failed(failedN, "an in-zone walk with a live drop walks to that mob");
    }
    if (bots::subhelp::approachOf(false, false, false, false, true, true) != bots::subhelp::Approach::Warp)
    {
        failed(failedN, "not in the zone still warps");
    }
    if (bots::subhelp::cachedMob(true, false) != bots::subhelp::CachedMob::Commit)
    {
        failed(failedN, "a free live mob is written onto the job");
    }
    if (bots::subhelp::cachedMob(true, true) != bots::subhelp::CachedMob::Drop || bots::subhelp::cachedMob(false, false) != bots::subhelp::CachedMob::Drop ||
        bots::subhelp::cachedMob(false, true) != bots::subhelp::CachedMob::Drop)
    {
        failed(failedN, "a claimed or dead cached mob keeps the old spot");
    }

    auto died = bots::subhelp::MobTrack{};
    died.id   = 7;
    died.up   = true;
    died      = bots::subhelp::sampleMob(died, false);
    if (died.kills != 1 || !died.killed || died.up || died.killed != bots::subhelp::resetIdle(true, false, false))
    {
        failed(failedN, "one alive-to-dead transition");
    }
    died = bots::subhelp::sampleMob(died, false);
    if (died.kills != 1)
    {
        failed(failedN, "a mob that stays dead is not another kill");
    }
    auto cleared = bots::subhelp::MobTrack{};
    cleared.id   = 7;
    cleared.up   = true;
    cleared.up   = false;
    cleared      = bots::subhelp::sampleMob(cleared, false);
    if (cleared.kills != 0)
    {
        failed(failedN, "clearing the alive flag before the sample drops the kill");
    }
    auto switched = bots::subhelp::MobTrack{};
    switched.id   = 7;
    switched.up   = true;
    switched      = bots::subhelp::sampleMob(switched, false);
    switched      = bots::subhelp::replaceMob(switched, 8, true);
    if (switched.kills != 1 || !switched.killed || switched.id != 8 || !switched.up)
    {
        failed(failedN, "a death sampled before the switch still counts, and the new mob is watched");
    }
    if (bots::subhelp::resetIdle(switched.up, true, false) || !bots::subhelp::idleFrom(switched.killed, false, false))
    {
        failed(failedN, "that kill restarts idle after the id changes");
    }
    switched = bots::subhelp::sampleMob(switched, false);
    if (switched.kills != 2 || !switched.killed)
    {
        failed(failedN, "the mob switched to still counts when it dies");
    }
    auto moved = bots::subhelp::MobTrack{};
    moved.id   = 7;
    moved.up   = true;
    moved      = bots::subhelp::sampleMob(moved, true);
    moved      = bots::subhelp::replaceMob(moved, 8, true);
    if (moved.kills != 0 || moved.killed || !moved.up || moved.id != 8)
    {
        failed(failedN, "switching while the old mob is alive is not a kill");
    }
    auto watched = moved;
    watched      = bots::subhelp::sampleMob(watched, false);
    if (watched.kills != 1 || !watched.killed)
    {
        failed(failedN, "a mob committed while alive counts when it dies");
    }
    moved.up = false;
    moved    = bots::subhelp::sampleMob(moved, false);
    if (moved.kills != 0)
    {
        failed(failedN, "forcing the new mob down before its death drops that kill");
    }
    auto spawn = bots::subhelp::MobTrack{};
    spawn.id   = 3;
    spawn      = bots::subhelp::sampleMob(spawn, true);
    if (spawn.kills != 0 || !spawn.up || spawn.killed)
    {
        failed(failedN, "a spawn is not a kill");
    }
    if (!bots::subhelp::idleFrom(true, false, false) || bots::subhelp::idleFrom(false, false, false) || !bots::subhelp::idleFrom(false, true, false) ||
        !bots::subhelp::idleFrom(false, false, true))
    {
        failed(failedN, "idle restarts on a kill, a window, or a pending respawn");
    }

    if (bots::subhelp::yesFrom(true, false, true, false, false) != bots::subhelp::YesKind::Asked)
    {
        failed(failedN, "a tell yes from the asked player counts in any region");
    }
    if (bots::subhelp::yesFrom(true, false, false, true, true) != bots::subhelp::YesKind::None)
    {
        failed(failedN, "a tell yes from anyone else does not count");
    }
    if (bots::subhelp::yesFrom(false, true, false, true, true) != bots::subhelp::YesKind::Shout)
    {
        failed(failedN, "a shout yes in the shout zone counts");
    }
    if (bots::subhelp::yesFrom(false, true, false, true, false) != bots::subhelp::YesKind::None || bots::subhelp::yesFrom(false, true, false, false, true) != bots::subhelp::YesKind::None)
    {
        failed(failedN, "a shout yes outside that zone, or for another bot, does not count");
    }
    if (!bots::subhelp::keepPlayerYes(true, true) || bots::subhelp::keepPlayerYes(true, false) || bots::subhelp::keepPlayerYes(false, true))
    {
        failed(failedN, "helpers keep a player who already said yes");
    }
    if (bots::subhelp::playerLeft(true, false, false, true) || !bots::subhelp::playerLeft(true, true, false, false) || bots::subhelp::playerLeft(true, true, true, true))
    {
        failed(failedN, "a yes is left only when the player is missing");
    }
    if (!bots::subhelp::playerLeft(false, false, false, true))
    {
        failed(failedN, "before a yes, another region is left");
    }

    if (failedN != 0)
    {
        std::cerr << failedN << " failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "ok\n";
    return EXIT_SUCCESS;
}
