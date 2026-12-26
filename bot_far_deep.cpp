// FAR_DEEP_SEARCH. The deeper far search on the zone's own navmesh. See bot_far_deep_query.h and bot_far_deep.h.

#include "bots.h"

#ifdef BOTS_NO_DEEP_SEARCH // bots.h, at farDeepOn

namespace bots
{

auto deepFarPath(NavMesh*, const position_t&, const position_t&) -> std::optional<DeepFarPath>
{
    return std::nullopt;
}

} // namespace bots

#else

#include "bot_far_deep.h"
#include "bot_far_deep_query.h"

#include "map/navmesh/detour_navmesh.h"
#include "map/navmesh/navmesh.h"

namespace bots
{

namespace
{

// DetourNavMesh keeps its dtNavMesh private and has no getter. An explicit template instantiation may name a private member
// ([temp.spec]/6), so the module reads the pointer without a core edit. The module never writes through it.
//
// THE COMPILER STOPS HERE ("navMesh_ is not a member", "cannot convert")? The server changed that member. Either
//  - put its new name in the OpenMember line below, if it still is a dtNavMesh*, or
//  - define BOTS_NO_DEEP_SEARCH (bots.h, at farDeepOn). The bots then use the server's own path search only.
struct MeshMember
{
    using type = dtNavMesh* DetourNavMesh::*;
    friend auto openMember(MeshMember) -> type;
};

template <typename Tag, typename Tag::type Member>
struct OpenMember
{
    friend auto openMember(Tag) -> typename Tag::type
    {
        return Member;
    }
};

template struct OpenMember<MeshMember, &DetourNavMesh::navMesh_>;

auto detourMesh(NavMesh* mesh) -> const dtNavMesh*
{
    auto* detour = dynamic_cast<DetourNavMesh*>(mesh);
    return detour != nullptr ? detour->*openMember(MeshMember{}) : nullptr;
}

} // namespace

auto deepFarPath(NavMesh* mesh, const position_t& from, const position_t& to) -> std::optional<DeepFarPath>
{
    // Read again on every call: a zone can swap or free its mesh between two searches.
    const auto* detour = detourMesh(mesh);
    if (detour == nullptr)
    {
        return std::nullopt;
    }
    static fardeep::Query query; // one for the process, about half a megabyte once used
    const auto            found = query.find(detour, { from.x, from.y, from.z }, { to.x, to.y, to.z }, fardeep::kNodes, fardeep::kPolys);
    DeepFarPath           out;
    out.partial    = found.partial;
    out.outOfNodes = found.outOfNodes;
    out.points.reserve(found.points.size());
    for (const auto& point : found.points)
    {
        out.points.push_back(position_t{ point.x, point.y, point.z, 0, 0 });
    }
    return out;
}

} // namespace bots

#endif // BOTS_NO_DEEP_SEARCH
