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
            it->second.pending = 0;
            it->second.gone    = false;
            return true;
        }
        if (it->second.pending == next)
        {
            it->second.gone = false;
            return true;
        }
        if (!free(next, owner))
        {
            return false;
        }
        it->second.pending = next;
        it->second.gone    = false;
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
        it->second.pending = 0;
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
        const Hold moved = it->second;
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

} // namespace bots
