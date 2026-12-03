//
// Camp-spot claims. No server types: tests/camp_claims_test.cc compiles this header alone.
//
// One owner holds one confirmed spot (the place they have arrived) and one pending spot
// (the place they are walking to). A party owner is a camp key. A solo owner is a character.
// Every spot takes one party or four solos. A pending claim counts toward that cap.
// A claim is never stored on a spot that does not resolve.
//
// commit takes the spot pending and drops whatever that owner held. arrive confirms it and
// drops the pending one. dryMove keeps a confirmed spot and adds a pending next; with no
// confirmed spot it is a commit. walkCut drops the pending claim. A capped first walk does
// not emit walkCut: that pending commit is the spot the party is still on. wipe drops both
// at once. markRemoved, markOff, and feature off drop claims that no longer resolve.
// ownerGone keeps the claims until the next sweep. leaderHandoff to the same key changes
// nothing. A different key takes the claims once; a key that already holds a claim is left
// alone, so a handoff never copies or discards a claim.
//

#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bots
{

class CampClaims
{
public:
    static constexpr int kPartyCap = 1;
    static constexpr int kSoloCap  = 4;

    struct Owner
    {
        enum class Kind : std::uint8_t
        {
            Party,
            Solo,
        };

        Kind          kind{ Kind::Party };
        std::uint32_t id{ 0 };

        static constexpr auto party(const std::uint32_t key) -> Owner
        {
            return Owner{ Kind::Party, key };
        }

        static constexpr auto solo(const std::uint32_t charId) -> Owner
        {
            return Owner{ Kind::Solo, charId };
        }

        constexpr auto operator==(const Owner&) const -> bool = default;
    };

    struct OwnerHash
    {
        auto operator()(const Owner& owner) const noexcept -> std::size_t
        {
            return (static_cast<std::size_t>(owner.kind) * 0x9E3779B1u) ^ static_cast<std::size_t>(owner.id);
        }
    };

    // A spot the machine can claim. gm marks die while CAMP_SPOTS is off. A built spot that
    // is off dies only while CAMP_SPOTS is on; with the switch off, the off list is ignored.
    void upsert(const std::uint32_t id, const std::uint16_t zone, const bool gm)
    {
        if (id == 0)
        {
            return;
        }
        auto& spot = spots_[id];
        spot.id    = id;
        spot.zone  = zone;
        spot.gm    = gm;
    }

    void setOffFlag(const std::uint32_t id, const bool off)
    {
        if (id == 0)
        {
            return;
        }
        auto& spot = spots_[id];
        spot.id    = id;
        spot.off   = off;
    }

    void setRemovedFlag(const std::uint32_t id, const bool removed)
    {
        if (id == 0)
        {
            return;
        }
        auto& spot = spots_[id];
        spot.id      = id;
        spot.removed = removed;
    }

    // GM marks that are no longer in the loaded list. Their claims go.
    void dropMarksExcept(const std::unordered_set<std::uint32_t>& live)
    {
        std::vector<std::uint32_t> gone;
        for (const auto& [id, spot] : spots_)
        {
            if (spot.gm && !live.contains(id))
            {
                gone.push_back(id);
            }
        }
        for (const auto id : gone)
        {
            spots_[id].removed = true;
            releaseSpot(id);
        }
    }

    // Drop claims naming this id. The spot record is left as it is.
    void releaseClaims(const std::uint32_t id)
    {
        releaseSpot(id);
    }

    void markRemoved(const std::uint32_t id)
    {
        if (id == 0)
        {
            return;
        }
        auto& spot   = spots_[id];
        spot.id      = id;
        spot.removed = true;
        releaseSpot(id);
    }

    // The local off command. The claim goes even when the spot still resolves
    // (a built spot while CAMP_SPOTS is off).
    void markOff(const std::uint32_t id)
    {
        if (id == 0)
        {
            return;
        }
        auto& spot = spots_[id];
        spot.id    = id;
        spot.off   = true;
        releaseSpot(id);
    }

    void markOn(const std::uint32_t id)
    {
        if (id == 0)
        {
            return;
        }
        const auto it = spots_.find(id);
        if (it == spots_.end())
        {
            return;
        }
        it->second.off = false;
    }

    // CAMP_SPOTS. Claims that no longer resolve are dropped.
    void setFeature(const bool on)
    {
        feature_ = on;
        reconcile();
    }

    auto feature() const -> bool
    {
        return feature_;
    }

    auto resolvable(const std::uint32_t id) const -> bool
    {
        const auto it = spots_.find(id);
        if (it == spots_.end())
        {
            return false;
        }
        const auto& spot = it->second;
        if (spot.removed)
        {
            return false;
        }
        if (spot.gm)
        {
            return feature_ && !spot.off;
        }
        if (!feature_)
        {
            return true;
        }
        return !spot.off;
    }

    auto known(const std::uint32_t id) const -> bool
    {
        return spots_.contains(id);
    }

    auto zoneOf(const std::uint32_t id) const -> std::uint16_t
    {
        const auto it = spots_.find(id);
        return it == spots_.end() ? 0 : it->second.zone;
    }

    auto isGm(const std::uint32_t id) const -> bool
    {
        const auto it = spots_.find(id);
        return it != spots_.end() && it->second.gm;
    }

    // Pending claim on spot. Replaces anything this owner already held.
    auto commit(const Owner owner, const std::uint32_t spot) -> bool
    {
        if (!acceptable(owner, spot))
        {
            return false;
        }
        Hold hold;
        hold.pending = spot;
        holds_[owner] = hold;
        return true;
    }

    // Confirmed claim. The pending one, and any previous confirmed spot, go.
    auto arrive(const Owner owner, const std::uint32_t spot) -> bool
    {
        if (!acceptable(owner, spot))
        {
            return false;
        }
        Hold hold;
        hold.stood   = spot;
        hold.arrived = true;
        holds_[owner] = hold;
        return true;
    }

    // Keep a confirmed spot and hold next pending. No confirmed spot: next is the pending claim.
    auto dryMove(const Owner owner, const std::uint32_t next) -> bool
    {
        if (owner.id == 0 || next == 0 || !resolvable(next))
        {
            return false;
        }
        const auto it = holds_.find(owner);
        const bool confirmed = it != holds_.end() && it->second.stood != 0 && it->second.arrived;
        if (!confirmed)
        {
            return commit(owner, next);
        }
        if (it->second.stood == next)
        {
            it->second.pending      = 0;
            it->second.gone         = false;
            it->second.arrivalGrace = false;
            return true;
        }
        // Same pending as the walk already held. Grace belongs to the return window that
        // noted it, not to this claim, so a later capped refusal gets its own one tick.
        if (it->second.pending == next)
        {
            it->second.gone         = false;
            it->second.arrivalGrace = false;
            return true;
        }
        if (!free(next, owner))
        {
            return false;
        }
        it->second.pending      = next;
        it->second.gone         = false;
        it->second.arrivalGrace = false;
        return true;
    }

    // The walk to the pending spot was cut. That claim goes. A confirmed spot stays.
    void walkCut(const Owner owner)
    {
        const auto it = holds_.find(owner);
        if (it == holds_.end())
        {
            return;
        }
        it->second.pending      = 0;
        it->second.arrivalGrace = false;
        if (it->second.stood != 0 && !resolvable(it->second.stood))
        {
            it->second.stood   = 0;
            it->second.arrived = false;
        }
        eraseIfEmpty(it);
    }

    // Same key: the claims stay where they are. A free key takes them. A key that already
    // holds a claim is refused, so nothing is copied and nothing is dropped.
    void leaderHandoff(const Owner from, const Owner to)
    {
        if (from.kind != Owner::Kind::Party || to.kind != Owner::Kind::Party)
        {
            return;
        }
        if (from.id == 0 || to.id == 0 || from == to)
        {
            return;
        }
        const auto it = holds_.find(from);
        if (it == holds_.end() || (it->second.stood == 0 && it->second.pending == 0))
        {
            return;
        }
        const auto dest = holds_.find(to);
        if (dest != holds_.end() && (dest->second.stood != 0 || dest->second.pending != 0))
        {
            return;
        }
        Hold moved         = it->second;
        moved.arrivalGrace = false;
        holds_.erase(it);
        holds_[to] = moved;
    }

    // The claims stay until sweep(). Lookups still count them.
    void ownerGone(const Owner owner)
    {
        const auto it = holds_.find(owner);
        if (it == holds_.end())
        {
            return;
        }
        it->second.gone = true;
    }

    template <typename Pred>
    void ownerGoneWhere(Pred pred)
    {
        for (auto& [owner, hold] : holds_)
        {
            if (pred(owner))
            {
                hold.gone = true;
            }
        }
    }

    void wipe(const Owner owner)
    {
        holds_.erase(owner);
    }

    void sweep()
    {
        for (auto it = holds_.begin(); it != holds_.end();)
        {
            if (it->second.gone)
            {
                it = holds_.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    // Drop a claim whose spot no longer resolves. A dead confirmed spot takes the pending
    // next with it; the caller commits that next again when the walk is still live.
    void reconcile()
    {
        std::vector<std::uint32_t> dead;
        for (auto& [owner, hold] : holds_)
        {
            (void)owner;
            const auto primary = hold.stood != 0 ? hold.stood : hold.pending;
            if (primary != 0 && !resolvable(primary))
            {
                dead.push_back(primary);
            }
            else if (hold.pending != 0 && !resolvable(hold.pending))
            {
                hold.pending = 0;
            }
        }
        for (const auto id : dead)
        {
            releaseSpot(id);
        }
        eraseEmpties();
    }

    // self is left out of the count, so the owner already on the spot still sees it as free.
    // alsoSolo, when set, is left out of the solo count. The party picker passes the leader
    // so that leader's own solo claim does not hide the spot the party is about to take.
    auto free(const std::uint32_t spot, const Owner self, const std::uint32_t alsoSolo = 0) const -> bool
    {
        if (spot == 0)
        {
            return false;
        }
        int solos   = 0;
        int parties = 0;
        for (const auto& [owner, hold] : holds_)
        {
            if (owner == self || !occupies(hold, spot))
            {
                continue;
            }
            if (alsoSolo != 0 && owner.kind == Owner::Kind::Solo && owner.id == alsoSolo)
            {
                continue;
            }
            if (owner.kind == Owner::Kind::Party)
            {
                ++parties;
            }
            else
            {
                ++solos;
            }
        }
        if (self.kind == Owner::Kind::Party)
        {
            return parties == 0 && solos == 0;
        }
        return parties == 0 && solos < kSoloCap;
    }

    auto crowd(const std::uint32_t spot) const -> int
    {
        if (spot == 0)
        {
            return 0;
        }
        int n = 0;
        for (const auto& [owner, hold] : holds_)
        {
            (void)owner;
            if (occupies(hold, spot))
            {
                ++n;
            }
        }
        return n;
    }

    auto standing(const Owner owner) const -> std::uint32_t
    {
        const auto it = holds_.find(owner);
        return it == holds_.end() ? 0 : it->second.stood;
    }

    auto next(const Owner owner) const -> std::uint32_t
    {
        const auto it = holds_.find(owner);
        return it == holds_.end() ? 0 : it->second.pending;
    }

    // The spot they are walking to, or the one they are standing on. Never a dead spot.
    auto walkTarget(const Owner owner) const -> std::uint32_t
    {
        const auto it = holds_.find(owner);
        if (it == holds_.end())
        {
            return 0;
        }
        if (it->second.pending != 0 && resolvable(it->second.pending))
        {
            return it->second.pending;
        }
        if (it->second.stood != 0 && resolvable(it->second.stood))
        {
            return it->second.stood;
        }
        return 0;
    }

    auto holds(const Owner owner) const -> bool
    {
        const auto it = holds_.find(owner);
        return it != holds_.end() && (it->second.stood != 0 || it->second.pending != 0);
    }

    auto arrived(const Owner owner) const -> bool
    {
        const auto it = holds_.find(owner);
        return it != holds_.end() && it->second.arrived && it->second.stood != 0;
    }

    // The tick returnUntil expires while a confirm of this hold is refused. The next capped
    // refusal clears. commit, arrive, walkCut, dryMove (including the same pending), and
    // leaderHandoff drop it. A reset returnUntil or a new outing does too, via clearArrivalGrace.
    auto arrivalGrace(const Owner owner) const -> bool
    {
        const auto it = holds_.find(owner);
        return it != holds_.end() && it->second.arrivalGrace;
    }

    void noteArrivalGrace(const Owner owner)
    {
        const auto it = holds_.find(owner);
        if (it == holds_.end())
        {
            return;
        }
        it->second.arrivalGrace = true;
    }

    // returnUntil was reset, or a new outing was published. The claim stays.
    void clearArrivalGrace(const Owner owner)
    {
        const auto it = holds_.find(owner);
        if (it == holds_.end())
        {
            return;
        }
        it->second.arrivalGrace = false;
    }

    auto gone(const Owner owner) const -> bool
    {
        const auto it = holds_.find(owner);
        return it != holds_.end() && it->second.gone;
    }

    auto owners() const -> std::vector<Owner>
    {
        std::vector<Owner> out;
        out.reserve(holds_.size());
        for (const auto& [owner, hold] : holds_)
        {
            (void)hold;
            out.push_back(owner);
        }
        return out;
    }

private:
    struct SpotRec
    {
        std::uint32_t id{ 0 };
        std::uint16_t zone{ 0 };
        bool          gm{ false };
        bool          off{ false };
        bool          removed{ false };
    };

    struct Hold
    {
        std::uint32_t stood{ 0 };
        std::uint32_t pending{ 0 };
        bool          arrived{ false };
        bool          gone{ false };
        bool          arrivalGrace{ false };
    };

    static auto occupies(const Hold& hold, const std::uint32_t spot) -> bool
    {
        return hold.stood == spot || hold.pending == spot;
    }

    auto acceptable(const Owner owner, const std::uint32_t spot) const -> bool
    {
        return owner.id != 0 && spot != 0 && resolvable(spot) && free(spot, owner);
    }

    void releaseSpot(const std::uint32_t spot)
    {
        if (spot == 0)
        {
            return;
        }
        std::vector<Owner> drop;
        for (auto& [owner, hold] : holds_)
        {
            if (hold.pending == spot)
            {
                hold.pending = 0;
            }
            if (hold.stood == spot)
            {
                drop.push_back(owner);
            }
        }
        for (const auto& owner : drop)
        {
            holds_.erase(owner);
        }
        eraseEmpties();
    }

    void eraseIfEmpty(const std::unordered_map<Owner, Hold, OwnerHash>::iterator it)
    {
        if (it->second.stood == 0 && it->second.pending == 0 && !it->second.gone)
        {
            holds_.erase(it);
        }
    }

    void eraseEmpties()
    {
        for (auto it = holds_.begin(); it != holds_.end();)
        {
            if (it->second.stood == 0 && it->second.pending == 0 && !it->second.gone)
            {
                it = holds_.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    std::unordered_map<std::uint32_t, SpotRec>    spots_;
    std::unordered_map<Owner, Hold, OwnerHash>    holds_;
    bool                                          feature_{ false };
};

// Caller decisions. The .cpp paths call these and the camp-claims test calls the same
// functions, so a copy of the old branch cannot keep the test green.

// The party claim is stored on the key the caller already chose. `lookedUp` is what a
// second lookup (ownerPartyId versus the party id the stay is under) would return. It is
// not a store key and not a release key.
inline auto partyClaimOwner(const std::uint32_t callerKey, const std::uint32_t /*lookedUp*/) -> std::uint32_t
{
    return callerKey;
}

// 0 keeps the hold. A failed claim releases the store key only, and only when the caller
// has already decided the move still happens.
inline auto commitReleaseKey(const std::uint32_t storeKey, const bool claimed) -> std::uint32_t
{
    return claimed ? 0u : storeKey;
}

// What commitTable stores. A named pin is committed only when the game-side open check
// passed. A refusal leaves the previous hold and publishes no walk. A pin with no spot
// (a place, a cluster, or a remote landing) releases the old hold; the caller is already
// committed to that walk.
enum class TableCommit : std::uint8_t
{
    Claimed, // pin is the pending walk
    Bare,    // no spot: the old hold was released
    Refused, // named pin refused: the old hold is untouched
};

inline auto commitTableClaim(CampClaims& claims, const CampClaims::Owner owner, const std::uint32_t pin, const bool admitted) -> TableCommit
{
    if (pin == 0)
    {
        if (owner.id != 0)
        {
            claims.wipe(owner);
        }
        return TableCommit::Bare;
    }
    if (admitted && claims.commit(owner, pin))
    {
        return TableCommit::Claimed;
    }
    return TableCommit::Refused;
}

enum class StoodFix : std::uint8_t
{
    Match,   // the confirmed spot is the stay
    Reclaim, // it is not: claim the stay spot, or wipe when that claim is refused
    Wipe,    // the stay names no spot
};

// After the pending next is cut. Reclaim whenever the confirmed spot is not the stay,
// including a hold left behind in another zone. Standing == 0 is only one of those cases.
inline auto stoodFix(const std::uint32_t standing, const std::uint32_t staySpot) -> StoodFix
{
    if (staySpot == 0)
    {
        return StoodFix::Wipe;
    }
    if (standing != staySpot)
    {
        return StoodFix::Reclaim;
    }
    return StoodFix::Match;
}

// What walkCut leaves as the confirmed spot. A confirmed spot that no longer resolves is gone,
// the same as walkCut clearing it. keepStoodClaim reads this before it admits the stay spot,
// so a match does not wipe the leader's solo claim.
inline auto standingAfterCut(const CampClaims& claims, const CampClaims::Owner owner) -> std::uint32_t
{
    const auto stood = claims.standing(owner);
    if (stood != 0 && !claims.resolvable(stood))
    {
        return 0;
    }
    return stood;
}

enum class StoodKeep : std::uint8_t
{
    Match,     // the confirmed spot is the stay
    Reclaimed, // the stay spot was confirmed
    Cleared,   // the hold was wiped; the caller zeros the stay spot
};

// keepStoodClaim. `canReclaim` is the game-side open check for the stay spot. A false answer,
// or an arrive that does not land, wipes a hold that is not the stay.
inline auto keepStoodRepair(CampClaims& claims, const CampClaims::Owner owner, const std::uint32_t staySpot, const bool canReclaim) -> StoodKeep
{
    claims.walkCut(owner);
    switch (stoodFix(claims.standing(owner), staySpot))
    {
    case StoodFix::Wipe:
        claims.wipe(owner);
        return StoodKeep::Cleared;
    case StoodFix::Reclaim:
        if (canReclaim && claims.arrive(owner, staySpot))
        {
            return StoodKeep::Reclaimed;
        }
        claims.wipe(owner);
        return StoodKeep::Cleared;
    case StoodFix::Match:
        return StoodKeep::Match;
    }
    return StoodKeep::Match;
}

// A solo claim was refused. A party that already holds a camp key refuses every solo spot,
// so picking another one only walks the bot in a loop. That case hunts with no spot.
enum class SoloAfterRefuse : std::uint8_t
{
    Loose,  // party holds a key: do not re-pick
    Repick, // this spot was full: another opening, then the one already held
};

inline auto soloRefuseAfter(const bool partyHoldsKey) -> SoloAfterRefuse
{
    return partyHoldsKey ? SoloAfterRefuse::Loose : SoloAfterRefuse::Repick;
}

enum class SoloStart : std::uint8_t
{
    Spot,  // the take landed; the caller walks the spot
    Place, // the camp named no spot; its place is the camp
    Loose, // the spot was refused and the row still has a live cluster
    Keep,  // refused, and no cluster: change nothing
};

// startSolo. `previewOk` is the free check. `claimLanded` is takeSoloSpot. A preview that
// passes and a take that fails is not Spot: a live cluster is Loose, and no cluster is Keep.
// Keep does not wipe. Place and Loose release the solo claim. The caller applies the walk.
inline auto soloStartClaim(CampClaims& claims, const CampClaims::Owner owner, const bool namedSpot, const bool previewOk, const bool claimLanded, const bool hasLoose) -> SoloStart
{
    SoloStart plan = SoloStart::Keep;
    if (!namedSpot)
    {
        plan = SoloStart::Place;
    }
    else if (previewOk && claimLanded)
    {
        plan = SoloStart::Spot;
    }
    else if (hasLoose)
    {
        plan = SoloStart::Loose;
    }
    if (plan == SoloStart::Place || plan == SoloStart::Loose)
    {
        if (owner.id != 0)
        {
            claims.wipe(owner);
        }
    }
    return plan;
}

enum class HeadOutMove : std::uint8_t
{
    Spot,       // the pin's spot can be claimed
    Place,      // the pin named no spot
    RemoteLand, // refused, and the zone is not on this process: the zone-line landing
    Cluster,    // refused, this process has the zone, and something there is alive
    Keep,       // refused and there is nowhere to walk: do not say, do not release, do not overwrite the stay
};

struct HeadOutPlan
{
    HeadOutMove move{ HeadOutMove::Keep };
    bool        announce{ false };
    bool        commit{ false };
};

// `hasLand` is the remote approach point (bestRemoteCamp's no-spot place). A remote zone
// has no local mob cluster: an empty cluster is not a reason to drop the camp.
inline auto headOutPlan(const bool pinHasSpot, const bool claimWouldLand, const bool remote, const bool hasCluster, const bool hasLand) -> HeadOutPlan
{
    if (!pinHasSpot)
    {
        return { HeadOutMove::Place, true, true };
    }
    if (claimWouldLand)
    {
        return { HeadOutMove::Spot, true, true };
    }
    if (remote && hasLand)
    {
        return { HeadOutMove::RemoteLand, true, true };
    }
    if (!remote && hasCluster)
    {
        return { HeadOutMove::Cluster, true, true };
    }
    return { HeadOutMove::Keep, false, false };
}

// A kept head-out drops the stored pin. The level check replaces a pin only when it is
// empty or it is the row the party is standing on, so a refused pin would be walked again
// and a free row would never be chosen. A real move keeps the pin it is walking.
inline auto headOutDropsPin(const HeadOutMove move) -> bool
{
    return move == HeadOutMove::Keep;
}

// A remote zone-line landing is a walk only when the approach exists and that landing is
// not blocked. bestRemoteCamp skips the same landing. A blocked one is not hasLand.
inline auto remoteLandOpen(const bool haveApproach, const bool landingBlocked) -> bool
{
    return haveApproach && !landingBlocked;
}

// A kept or refused head-out. A camp or a pull clears the leave request on this attempt:
// leaving it set makes a later head-out break a camp the party was led to. A town party
// (neither held) keeps the request so the next kHeadOutWait can try again. The attempt
// that makes three refusals expires it. `refusals` is how many this request has already survived.
inline constexpr int kDepartRefusals = 3;

enum class DepartRefuse : std::uint8_t
{
    Keep,  // town request, retries remain
    Clear, // a camp, a pull, or the third refusal
};

inline auto departAfterRefuse(const bool heldCamp, const bool heldPull, const int refusals) -> DepartRefuse
{
    if (heldCamp || heldPull || refusals + 1 >= kDepartRefusals)
    {
        return DepartRefuse::Clear;
    }
    return DepartRefuse::Keep;
}

// The request already survived a refusal, and a camp or a pull is held now. Clear it
// before this tick treats the old "let's go" as "leave the camp". A fresh request
// (refusals == 0) is a real leave and stays set.
inline auto departHeldClears(const bool heldCamp, const bool heldPull, const int refusals) -> bool
{
    return refusals > 0 && (heldCamp || heldPull);
}

// Side effects of a head-out, applied only after this returns. Keep breaks nothing:
// the pull stays, nothing is said, and nothing is released. Whether the leave request
// is cleared is departAfterRefuse. Any other move may break the pull and say.
struct HeadOutcome
{
    bool breakPull{ false };
    bool say{ false };
    bool commit{ false };
    bool abandon{ false };
    bool clearDepart{ false };
};

inline auto headOutApply(const HeadOutMove move, const bool planAnnounces, const bool outgrownGo, const bool heldPull, const bool heldCamp, const int refusals) -> HeadOutcome
{
    if (move == HeadOutMove::Keep)
    {
        const bool clear = departAfterRefuse(heldCamp, heldPull, refusals) == DepartRefuse::Clear;
        return HeadOutcome{ false, false, false, true, clear };
    }
    return HeadOutcome{ true, planAnnounces && outgrownGo, true, false, false };
}

enum class ArrivalRefuse : std::uint8_t
{
    Retry, // the hold is still this spot: try the confirm again
    Clear, // wipe and zero the stay. Do not confirm the spot they walked away from.
};

// A refused arrival confirm. `holdKey` is the camp key (0 is not a hold). `arrived` is the
// party standing on the spot this tick. `capped` is returnUntil. The caller only enters
// once they have arrived, so `capped` used to be ignored and a matching hold retried every
// tick. returnUntil stayed set, endHeadOut never ran, and keepStoodClaim never ran.
// Inside the cap, retry. The tick the cap expires retries once. The next capped refusal
// Clears. Clear wipes only when the camp key is not 0.
inline auto arrivalRefuseClaim(CampClaims& claims, const CampClaims::Owner owner, const std::uint32_t want, const std::uint32_t holdKey, const bool arrived, const bool capped) -> ArrivalRefuse
{
    const bool holdMatches = holdKey != 0 && (claims.next(owner) == want || claims.standing(owner) == want);
    if (holdMatches && !capped)
    {
        return ArrivalRefuse::Retry;
    }
    if (holdMatches && arrived && !claims.arrivalGrace(owner))
    {
        claims.noteArrivalGrace(owner);
        return ArrivalRefuse::Retry;
    }
    if (holdKey != 0)
    {
        claims.wipe(owner);
    }
    return ArrivalRefuse::Clear;
}

enum class DeadMarkStep : std::uint8_t
{
    TryAnother, // a leader is online: one more live spot of the row before giving up
    Walk,       // that spot was claimed
    Halt,       // no leader, or nothing else free: the unclaimed walk does not continue
    Held,       // this party already holds the next: a later tick must not drop it
};

// alreadyHeld is the claim from an earlier tick. This pass runs again while the stood id
// is still dead, including a tick whose leader is zoning. That tick is not a new refusal.
inline auto deadMarkAfterRefuse(const bool leaderOnline, const bool alreadyHeld = false) -> DeadMarkStep
{
    if (alreadyHeld)
    {
        return DeadMarkStep::Held;
    }
    return leaderOnline ? DeadMarkStep::TryAnother : DeadMarkStep::Halt;
}

inline auto deadMarkAfterTry(const bool claimed) -> DeadMarkStep
{
    return claimed ? DeadMarkStep::Walk : DeadMarkStep::Halt;
}

// A replacement for a dead mark is claimed either way. The walk record is rewritten only
// when this key already has a camp walk or an outing. Creating one here leaves a stale
// campWalks entry until the return cap.
enum class DeadAim : std::uint8_t
{
    Aim,
    ClaimOnly,
};

inline auto deadMarkAim(const bool hasWalk, const bool hasOuting) -> DeadAim
{
    return (hasWalk || hasOuting) ? DeadAim::Aim : DeadAim::ClaimOnly;
}

// What noteDeadCampMarks does once the stood id is dead and the next still resolves.
// `nextClaimed` is the claim of that next. `replacementFree` is another live spot of the row.
// A replacement is aimed only when this key already has a camp walk or an outing.
// ClaimOnly does not keep the claim and does not reset the dry clock: nobody is walking
// to that spot, and clearing the clock would make the party wait a fresh dry interval.
enum class DeadMarkAct : std::uint8_t
{
    Held,    // this party already holds the next
    Kept,    // the current next was claimed; the dry clock stays
    Aim,     // a replacement was free and a walk or an outing will take it
    Release, // a replacement was free and nobody is walking: do not keep it, and make the dry clock due
    Halt,    // no leader, or nothing else free
};

struct DeadMarkPlan
{
    DeadMarkAct act{ DeadMarkAct::Halt };
    bool        resetDry{ false };
    bool        leaveDryDue{ false };
    bool        aim{ false };
};

inline auto noteDeadMarkNext(const bool leaderOnline, const bool alreadyHeld, const bool nextClaimed, const bool replacementFree, const bool hasWalk, const bool hasOuting) -> DeadMarkPlan
{
    if (deadMarkAfterRefuse(leaderOnline, alreadyHeld) == DeadMarkStep::Held)
    {
        return { DeadMarkAct::Held, false, false, false };
    }
    if (deadMarkAfterTry(nextClaimed) == DeadMarkStep::Walk)
    {
        return { DeadMarkAct::Kept, false, false, false };
    }
    if (!nextClaimed && deadMarkAfterRefuse(leaderOnline, alreadyHeld) == DeadMarkStep::TryAnother && replacementFree)
    {
        if (deadMarkAim(hasWalk, hasOuting) == DeadAim::Aim)
        {
            return { DeadMarkAct::Aim, true, false, true };
        }
        return { DeadMarkAct::Release, false, true, false };
    }
    return { DeadMarkAct::Halt, false, false, false };
}

// Release side effects. The pending next is cut (the caller's clearCampNext is this
// walkCut). spotNext becomes 0. The dry clock is due even when one is already running:
// a fresh interval would wait on a spot nobody is walking to. `clockRunning` is that
// clock; Release does not keep it.
struct DeadNextRelease
{
    std::uint32_t spotNext{ 0 };
    bool          clearNext{ false };
    bool          dryDue{ false };
};

inline auto releaseDeadNext(CampClaims& claims, const CampClaims::Owner owner, const bool clockRunning) -> DeadNextRelease
{
    claims.walkCut(owner);
    (void)clockRunning;
    return DeadNextRelease{ 0, true, true };
}

enum class FeatureSync : std::uint8_t
{
    None,  // the machine already matches the switch
    Now,   // off to on: a claim this tick has to see the marks
    Defer, // on to off: the end-of-tick sweep drops the claims, after the walks are mended
};

inline auto featureSyncOnClaim(const bool machineOn, const bool switchOn) -> FeatureSync
{
    if (machineOn == switchOn)
    {
        return FeatureSync::None;
    }
    if (!machineOn && switchOn)
    {
        return FeatureSync::Now;
    }
    return FeatureSync::Defer;
}

// admitClaim. The decision only. Now means the caller reloads marks and the off list,
// then flips the flag (syncCampClaims). Flipping here runs reconcile before that reload
// and drops a claim the reloaded flags would have kept. Defer does not flip, so an
// on-to-off change in the middle of the tick does not free marks the stays still name.
inline auto claimFeatureSync(const CampClaims& claims, const bool switchOn) -> FeatureSync
{
    return featureSyncOnClaim(claims.feature(), switchOn);
}

} // namespace bots
