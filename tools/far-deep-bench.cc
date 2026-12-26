// Bench and offline driver for bot_far_deep_query.h: the module's own search on .nav files, with the real Detour.
// Not part of the xi_map build. D = Detour's source folder (.cpm-cache/recastnavigation/<hash>/Detour):
//   g++ -std=c++20 -O2 -DNDEBUG -I. -I$D/Include -x c++ tools/far-deep-bench.cc $D/Source/*.cpp -o far-deep-bench
// time:  far-deep-bench time MESHDIR NODES,NODES.. MAXPOLYS REPEAT < jobs     a job line: Zone_File x y z x y z
//        one line per job and node count: job nodes ms found partial outOfNodes polys points
// serve: far-deep-bench serve FILE.nav    lines "nodes maxpolys x y z x y z", answers "found partial polys n outOfNodes x y z .."

#include "bot_far_deep_query.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{

struct SetHeader
{
    int             magic;
    int             version;
    int             numTiles;
    dtNavMeshParams params;
};

struct TileHeader
{
    dtTileRef tileRef;
    int       dataSize;
};

// DetourNavMesh::load
auto load(const std::string& name) -> dtNavMesh*
{
    std::ifstream file(name, std::ios::binary);
    SetHeader     header{};
    if (!file.read(reinterpret_cast<char*>(&header), sizeof(header)) || header.version != 1)
    {
        return nullptr;
    }
    auto* mesh = dtAllocNavMesh();
    if (dtStatusFailed(mesh->init(&header.params)))
    {
        return nullptr;
    }
    for (int i = 0; i < header.numTiles; ++i)
    {
        TileHeader tile{};
        file.read(reinterpret_cast<char*>(&tile), sizeof(tile));
        if (!tile.tileRef || !tile.dataSize)
        {
            break;
        }
        auto* data = static_cast<unsigned char*>(dtAlloc(static_cast<std::size_t>(tile.dataSize), DT_ALLOC_PERM));
        file.read(reinterpret_cast<char*>(data), tile.dataSize);
        mesh->addTile(data, tile.dataSize, DT_TILE_FREE_DATA, tile.tileRef, nullptr);
    }
    return mesh;
}

auto serve(const char* name) -> int
{
    const auto* mesh = load(name);
    if (mesh == nullptr)
    {
        return 1;
    }
    std::map<int, bots::fardeep::Query> queries; // one per count: a query never shrinks its node pool
    std::string                         line;
    while (std::getline(std::cin, line))
    {
        std::istringstream   in(line);
        int                  nodes{};
        int                  polys{};
        bots::fardeep::Point a;
        bots::fardeep::Point b;
        in >> nodes >> polys >> a.x >> a.y >> a.z >> b.x >> b.y >> b.z;
        const auto path = queries[nodes].find(mesh, a, b, nodes, polys);
        std::printf("%d %d %d %zu %d", path.found, path.partial, path.polys, path.points.size(), path.outOfNodes);
        for (const auto& p : path.points)
        {
            std::printf(" %.3f %.3f %.3f", static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z));
        }
        std::printf("\n");
        std::fflush(stdout);
    }
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && std::strcmp(argv[1], "serve") == 0)
    {
        return serve(argv[2]);
    }
    if (argc != 6 || std::strcmp(argv[1], "time") != 0)
    {
        std::fprintf(stderr, "see the top of far-deep-bench.cc\n");
        return 2;
    }
    std::vector<int>   counts;
    std::istringstream list(argv[3]);
    for (std::string part; std::getline(list, part, ',');)
    {
        counts.push_back(std::stoi(part));
    }
    const int                              maxPolys = std::stoi(argv[4]);
    const int                              repeat   = std::stoi(argv[5]);
    std::map<std::string, const dtNavMesh*> meshes;
    std::map<int, bots::fardeep::Query>    queries; // one per count: a query never shrinks its node pool
    std::string                            line;
    for (int job = 0; std::getline(std::cin, line); ++job)
    {
        std::istringstream   in(line);
        std::string          zone;
        bots::fardeep::Point a;
        bots::fardeep::Point b;
        in >> zone >> a.x >> a.y >> a.z >> b.x >> b.y >> b.z;
        if (!meshes.contains(zone))
        {
            meshes[zone] = load(std::string(argv[2]) + "/" + zone + ".nav");
        }
        for (const int nodes : counts)
        {
            double              best = 1e9;
            bots::fardeep::Path path;
            for (int i = 0; i < repeat; ++i)
            {
                const auto began = std::chrono::steady_clock::now();
                path             = queries[nodes].find(meshes[zone], a, b, nodes, maxPolys);
                best             = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
            }
            std::printf("%d %d %.4f %d %d %d %d %zu\n", job, nodes, best, path.found, path.partial, path.outOfNodes, path.polys, path.points.size());
        }
    }
    return 0;
}
