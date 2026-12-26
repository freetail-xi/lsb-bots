// FAR_DEEP_SEARCH: the module's own Detour query for a far walk. It runs on the zone's mesh, which it only reads, with more
// search nodes than the server's query (2048, detour_navmesh.cpp kMaxNavPolys). Everything else follows
// DetourNavMesh::findPath with clearance 0 and no avoided links: filter, poly pick box, straightening, the partial rule and
// the trimmed last point. Only Detour headers, so tools/far-deep-bench.cc runs the same code.
#pragma once

#include <DetourCommon.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <vector>

namespace bots::fardeep
{

// Game coordinates: y grows downward.
struct Point
{
    float x{};
    float y{};
    float z{};
};

struct Path
{
    bool               found{};
    bool               partial{};
    bool               outOfNodes{}; // the search stopped at the node limit, not at the edge of what it can reach
    int                polys{};
    std::vector<Point> points; // the start is left out, as in PathResult
};

// The same numbers as detour_navmesh.cpp.
inline constexpr float          kPickBox[3]   = { 2.5f, 5.0f, 2.5f };
inline constexpr unsigned short kIncludeFlags = 0xffff;
inline constexpr unsigned short kExcludeFlags = 0x0010; // disabled polygons
inline constexpr float          kPartialEnd   = 5.0f;

class Query
{
public:
    // The mesh is bound again on every call: a zone may have swapped or freed the last one. maxPolys caps the corridor and the
    // straightened points. Detour never shrinks a query's node pool, so one Query keeps the largest maxNodes it was given.
    auto find(const dtNavMesh* mesh, const Point& start, const Point& end, const int maxNodes, const int maxPolys) -> Path
    {
        Path out;
        if (mesh == nullptr || maxNodes <= 0 || maxPolys <= 0 || dtStatusFailed(query_.init(mesh, maxNodes)))
        {
            return out;
        }
        polys_.resize(static_cast<std::size_t>(maxPolys));
        straight_.resize(static_cast<std::size_t>(maxPolys) * 3);

        dtQueryFilter filter;
        filter.setIncludeFlags(kIncludeFlags);
        filter.setExcludeFlags(kExcludeFlags);

        const float from[3] = { start.x, -start.y, -start.z };
        const float goal[3] = { end.x, -end.y, -end.z };
        float       fromOn[3]{};
        float       goalOn[3]{};
        dtPolyRef   fromRef = 0;
        dtPolyRef   goalRef = 0;
        if (dtStatusFailed(query_.findNearestPoly(from, kPickBox, &filter, &fromRef, fromOn)) || !mesh->isValidPolyRef(fromRef) ||
            dtStatusFailed(query_.findNearestPoly(goal, kPickBox, &filter, &goalRef, goalOn)) || !mesh->isValidPolyRef(goalRef))
        {
            return out;
        }
        const auto status = query_.findPath(fromRef, goalRef, fromOn, goalOn, &filter, polys_.data(), &out.polys, maxPolys);
        if (dtStatusFailed(status) || out.polys <= 0)
        {
            return out;
        }
        out.outOfNodes = dtStatusDetail(status, DT_OUT_OF_NODES);

        int count = 0;
        if (dtStatusFailed(query_.findStraightPath(fromOn, goalOn, polys_.data(), out.polys, straight_.data(), nullptr, nullptr, &count, maxPolys)) || count <= 0)
        {
            return out;
        }
        // The core calls a corridor cut at its polygon limit whole. Here an end short of the goal is always partial.
        const bool   cut  = dtStatusDetail(status, DT_PARTIAL_RESULT) || dtStatusDetail(status, DT_BUFFER_TOO_SMALL) || count >= maxPolys;
        const float* last = &straight_[static_cast<std::size_t>(count - 1) * 3];
        if (cut && dtVdistSqr(last, goalOn) > kPartialEnd * kPartialEnd)
        {
            out.partial = true;
            if (count > 2)
            {
                --count;
            }
        }
        if (count <= 1)
        {
            return out;
        }
        out.points.reserve(static_cast<std::size_t>(count - 1));
        for (int i = 1; i < count; ++i)
        {
            const float* at = &straight_[static_cast<std::size_t>(i) * 3];
            out.points.push_back(Point{ at[0], -at[1], -at[2] });
        }
        out.found = true;
        return out;
    }

private:
    dtNavMeshQuery         query_;
    std::vector<dtPolyRef> polys_;
    std::vector<float>     straight_;
};

} // namespace bots::fardeep
