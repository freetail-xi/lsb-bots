#!/usr/bin/env python3
"""Ask a zone's Detour navmesh and XiMesh collision file where the ground is.

Game coordinates are (x, y, z) with y growing downward. The navmesh file is
Detour (right-handed, y up). The server flips both signs on the way in and
out (DetourNavMesh::toDetour / fromDetour): file (x, y, z) is game (x, -y, -z).
The XiMesh file is already in game coordinates (XiMeshImpl::query).

A point is "X Z", or "X,Y,Z" as one word to pick the floor nearest height Y.
"X Z" alone takes the topmost floor where floors overlap.

Python 3 standard library only. Run with python3 -I.
"""

from __future__ import annotations

import argparse
import contextlib
import heapq
import io
import math
import re
import struct
import sys
import tempfile
import zlib
from collections import defaultdict
from pathlib import Path

# Detour tile constants (DT_POLYREF64 off, navmesh version 7).
SET_MAGIC = 0x4D534554  # 'MSET' on disk as TESM
TILE_MAGIC = 0x444E4156  # 'DNAV' on disk as VAND
SET_VERSION = 1
TILE_VERSION = 7
EXT_LINK = 0x8000
VERTS_PER_POLY = 6
POLY_BYTES = 32
HEADER_BYTES = 100
DETAIL_BYTES = 12
LINK_BYTES = 12
BV_BYTES = 16
OFFMESH_BYTES = 36
OFFMESH_BIDIR = 1  # DT_OFFMESH_CON_BIDIR: the server walks the link both ways, up as well as down
CELL = 4.0
SLOPE_PER_YALM = 0.5
RAY_LIFT = 0.4  # upward: game y decreases
FLOOR_BAND = 3.0
SAME_FLOOR = 4.0  # a floor right at the point this close to the asked height is taken without looking beside it
MID_SLACK = 0.02
SNAP_ON = 0.5
SNAP_REPORT = 2.5
MAX_SAMPLES = 20000
TERRAIN = {
    0: "object",
    1: "path",
    2: "grass",
    3: "sand",
    4: "snow",
    5: "stone",
    6: "metal",
    7: "wood",
    8: "shallow_water",
    9: "deep_water",
    10: "unknown",
}
WATER = {8, 9}
CARDINAL = (0, 2, 4, 6)
DIR_DELTA = {
    0: (1, 0),
    2: (0, 1),
    4: (-1, 0),
    6: (0, -1),
}


class ParseError(Exception):
    pass


class Floor:
    __slots__ = ("y", "materials", "barrier")

    def __init__(self, y: float, material: int, barrier: bool) -> None:
        self.y = y
        self.materials = {material}
        self.barrier = barrier

    def name(self) -> str:
        parts = [TERRAIN.get(m, str(m)) for m in sorted(self.materials)]
        if self.barrier:
            parts.append("barrier")
        return "+".join(parts)

    def water(self) -> bool:
        return (not self.barrier) and self.materials <= WATER


class Poly:
    __slots__ = (
        "gid",
        "tx",
        "ty",
        "index",
        "verts",
        "neis",
        "xmin",
        "xmax",
        "zmin",
        "zmax",
        "detail",
        "flags",
        "area",
        "kind",
        "included",
        "linked",
    )

    def __init__(self) -> None:
        self.gid = -1
        self.tx = 0
        self.ty = 0
        self.index = 0
        self.verts: list[tuple[float, float, float]] = []
        self.neis: tuple[int, ...] = ()
        self.xmin = self.xmax = self.zmin = self.zmax = 0.0
        self.detail: list[tuple[tuple[float, float, float], tuple[float, float, float], tuple[float, float, float]]] = []
        self.flags = 0
        self.area = 0
        self.kind = "ground"
        self.included = False
        self.linked: list[bool] = []


def f2(value: float) -> str:
    if abs(value) < 5e-4:
        value = 0.0
    return f"{value:.2f}"


def label_at(x: float, z: float, y: float | None = None) -> str:
    return f"{f2(x)} {f2(z)}" if y is None else f"{f2(x)},{f2(y)},{f2(z)}"


def fmt_pt(x: float, y: float, z: float) -> str:
    return f"({f2(x)}, {f2(y)}, {f2(z)})"


def align4(size: int) -> int:
    return size if size % 4 == 0 else size + (4 - size % 4)


def flag_names(flags: int) -> str:
    names: list[str] = []
    if flags & 0x1:
        names.append("walk")
    if flags & 0x2:
        names.append("swim")
    if flags & 0x4:
        names.append("door")
    if flags & 0x8:
        names.append("jump")
    if flags & 0x10:
        names.append("disabled")
    rest = flags & ~0x1F
    if rest:
        names.append(hex(rest))
    return "+".join(names) if names else "none"


def passes_filter(flags: int) -> bool:
    # dtQueryFilter with include-all and exclude DISABLED. A zero flag matches nothing.
    return flags != 0 and (flags & 0x10) == 0


def closest_height(
    px: float,
    pz: float,
    a: tuple[float, float, float],
    b: tuple[float, float, float],
    c: tuple[float, float, float],
) -> float | None:
    # dtClosestHeightPointTriangle: xz barycentric, interpolated y.
    v0x, v0y, v0z = c[0] - a[0], c[1] - a[1], c[2] - a[2]
    v1x, v1y, v1z = b[0] - a[0], b[1] - a[1], b[2] - a[2]
    v2x, v2z = px - a[0], pz - a[2]
    denom = v0x * v1z - v0z * v1x
    if abs(denom) < 1e-6:
        return None
    u = v1z * v2x - v1x * v2z
    v = v0x * v2z - v0z * v2x
    if denom < 0:
        denom = -denom
        u = -u
        v = -v
    if u >= 0.0 and v >= 0.0 and (u + v) <= denom:
        return a[1] + (v0y * u + v1y * v) / denom
    return None


def segment_hits(
    ox: float,
    oy: float,
    oz: float,
    dx: float,
    dy: float,
    dz: float,
    a: tuple[float, float, float],
    b: tuple[float, float, float],
    c: tuple[float, float, float],
) -> bool:
    # Moller-Trumbore. Direction is the full segment, not a unit vector.
    e1x, e1y, e1z = b[0] - a[0], b[1] - a[1], b[2] - a[2]
    e2x, e2y, e2z = c[0] - a[0], c[1] - a[1], c[2] - a[2]
    hx = dy * e2z - dz * e2y
    hy = dz * e2x - dx * e2z
    hz = dx * e2y - dy * e2x
    denom = e1x * hx + e1y * hy + e1z * hz
    if -1e-7 < denom < 1e-7:
        return False
    inv = 1.0 / denom
    sx, sy, sz = ox - a[0], oy - a[1], oz - a[2]
    u = inv * (sx * hx + sy * hy + sz * hz)
    if u < 0.0 or u > 1.0:
        return False
    qx = sy * e1z - sz * e1y
    qy = sz * e1x - sx * e1z
    qz = sx * e1y - sy * e1x
    v = inv * (dx * qx + dy * qy + dz * qz)
    if v < 0.0 or u + v > 1.0:
        return False
    t = inv * (e2x * qx + e2y * qy + e2z * qz)
    return 1e-7 < t <= 1.0


def overlap_slabs(
    amin: tuple[float, float],
    amax: tuple[float, float],
    bmin: tuple[float, float],
    bmax: tuple[float, float],
    px: float,
    py: float,
) -> bool:
    # Detour's overlapSlabs. [0] is the portal axis, [1] is height.
    minx = max(amin[0] + px, bmin[0] + px)
    maxx = min(amax[0] - px, bmax[0] - px)
    if minx > maxx:
        return False
    da = amax[0] - amin[0]
    db = bmax[0] - bmin[0]
    if abs(da) < 1e-8 or abs(db) < 1e-8:
        return False
    ad = (amax[1] - amin[1]) / da
    ak = amin[1] - ad * amin[0]
    bd = (bmax[1] - bmin[1]) / db
    bk = bmin[1] - bd * bmin[0]
    aminy = ad * minx + ak
    amaxy = ad * maxx + ak
    bminy = bd * minx + bk
    bmaxy = bd * maxx + bk
    dmin = bminy - aminy
    dmax = bmaxy - amaxy
    if dmin * dmax < 0.0:
        return True
    thr = (py * 2.0) * (py * 2.0)
    return dmin * dmin <= thr or dmax * dmax <= thr


def slab_ends(va: tuple[float, float, float], vb: tuple[float, float, float], side: int) -> tuple[float, tuple[float, float], tuple[float, float]] | None:
    if side in (0, 4):
        coord, a_axis, b_axis = va[0], va[2], vb[2]
    elif side in (2, 6):
        coord, a_axis, b_axis = va[2], va[0], vb[0]
    else:
        return None
    if a_axis <= b_axis:
        return coord, (a_axis, va[1]), (b_axis, vb[1])
    return coord, (b_axis, vb[1]), (a_axis, va[1])


def portals_touch(
    va: tuple[float, float, float],
    vb: tuple[float, float, float],
    vc: tuple[float, float, float],
    vd: tuple[float, float, float],
    side: int,
    climb: float,
) -> bool:
    # `side` is the target edge's direction, which is what findConnectingPolys measures both edges with.
    left = slab_ends(va, vb, side)
    right = slab_ends(vc, vd, side)
    if left is None or right is None:
        return False
    if abs(left[0] - right[0]) > 0.01:
        return False
    return overlap_slabs(left[1], left[2], right[1], right[2], 0.01, climb)


def seg_seg(
    ax: float,
    az: float,
    bx: float,
    bz: float,
    cx: float,
    cz: float,
    dx: float,
    dz: float,
) -> tuple[float, float, float]:
    # Closest points on segments AB and CD in xz. Returns distance, s on AB, t on CD.
    ux, uz = bx - ax, bz - az
    vx, vz = dx - cx, dz - cz
    wx, wz = ax - cx, az - cz
    aa = ux * ux + uz * uz
    bb = ux * vx + uz * vz
    cc = vx * vx + vz * vz
    dd = ux * wx + uz * wz
    ee = vx * wx + vz * wz
    if aa <= 1e-12 and cc <= 1e-12:
        return math.hypot(ax - cx, az - cz), 0.0, 0.0
    if aa <= 1e-12:
        sc = 0.0
        tc = min(1.0, max(0.0, ee / cc))
    elif cc <= 1e-12:
        tc = 0.0
        sc = min(1.0, max(0.0, -dd / aa))
    else:
        denom = aa * cc - bb * bb
        sc = 0.0 if abs(denom) < 1e-12 else min(1.0, max(0.0, (bb * ee - cc * dd) / denom))
        tc = (bb * sc + ee) / cc
        if tc < 0.0:
            tc = 0.0
            sc = min(1.0, max(0.0, -dd / aa))
        elif tc > 1.0:
            tc = 1.0
            sc = min(1.0, max(0.0, (bb - dd) / aa))
    px, pz = ax + ux * sc, az + uz * sc
    qx, qz = cx + vx * tc, cz + vz * tc
    return math.hypot(px - qx, pz - qz), sc, tc


def lattice(value: float) -> int:
    return int(math.floor(value + 0.5))


class UnionFind:
    def __init__(self, count: int) -> None:
        self.parent = list(range(count))
        self.rank = [0] * count

    def find(self, item: int) -> int:
        parent = self.parent
        while parent[item] != item:
            parent[item] = parent[parent[item]]
            item = parent[item]
        return item

    def union(self, left: int, right: int) -> None:
        left, right = self.find(left), self.find(right)
        if left == right:
            return
        if self.rank[left] < self.rank[right]:
            left, right = right, left
        self.parent[right] = left
        if self.rank[left] == self.rank[right]:
            self.rank[left] += 1

    def copy(self) -> UnionFind:
        other = UnionFind(0)
        other.parent = self.parent.copy()
        other.rank = self.rank.copy()
        return other


def _need(buf: bytes, offset: int, size: int, path: str, what: str) -> None:
    if offset < 0 or size < 0 or offset + size > len(buf):
        raise ParseError(f"cannot parse {what} {path}: truncated at offset {offset}")


def load_nav(path: str, blob: bytes | None = None) -> NavMesh:
    data = blob if blob is not None else Path(path).read_bytes()
    if len(data) < 40:
        raise ParseError(f"cannot parse navmesh {path}: file is smaller than the set header")
    magic, version, num_tiles = struct.unpack_from("<iii", data, 0)
    if magic != SET_MAGIC:
        raise ParseError(f"cannot parse navmesh {path}: bad magic {magic:#x}, expected TESM")
    if version != SET_VERSION:
        raise ParseError(f"cannot parse navmesh {path}: unsupported set version {version}")
    if num_tiles < 0:
        raise ParseError(f"cannot parse navmesh {path}: negative tile count")
    orig = struct.unpack_from("<3f", data, 12)
    tile_w, tile_h = struct.unpack_from("<2f", data, 24)
    if tile_w <= 0 or tile_h <= 0 or not all(math.isfinite(v) for v in (*orig, tile_w, tile_h)):
        raise ParseError(f"cannot parse navmesh {path}: bad tile grid")
    mesh = NavMesh(path, orig, tile_w, tile_h)
    offset = 40
    for index in range(num_tiles):
        _need(data, offset, 8, path, "navmesh")
        _tile_ref, data_size = struct.unpack_from("<II", data, offset)
        offset += 8
        if data_size <= 0:
            raise ParseError(f"cannot parse navmesh {path}: tile {index} has no payload")
        _need(data, offset, data_size, path, "navmesh")
        tile_blob = data[offset : offset + data_size]
        offset += data_size
        mesh.add_tile(index, tile_blob)
    if offset != len(data):
        raise ParseError(f"cannot parse navmesh {path}: {len(data) - offset} trailing bytes after {num_tiles} tiles")
    mesh.link()
    return mesh


class NavMesh:
    def __init__(self, path: str, orig: tuple[float, float, float], tile_w: float, tile_h: float) -> None:
        self.path = path
        self.orig = orig
        self.tile_w = tile_w
        self.tile_h = tile_h
        self.tiles: list[dict] = []
        self.by_coord: dict[tuple[int, int], list[dict]] = defaultdict(list)
        self.ground: list[Poly] = []
        self.uf_ground: UnionFind | None = None
        self.uf_full: UnionFind | None = None
        self.borders: dict[int, list[tuple[tuple[float, float, float], tuple[float, float, float]]]] = defaultdict(list)
        self.drops: list[tuple[int, int]] = []
        self.climbs: set[tuple[int, int]] = set()  # drops stored as two-way
        self.game_bbox = [math.inf, math.inf, math.inf, -math.inf, -math.inf, -math.inf]
        self._stats: dict[tuple[str, int], dict] = {}

    def add_tile(self, index: int, blob: bytes) -> None:
        if len(blob) < HEADER_BYTES or struct.unpack_from("<i", blob, 0)[0] != TILE_MAGIC:
            raise ParseError(f"cannot parse navmesh {self.path}: tile {index} is not a Detour tile (expected VAND)")
        version = struct.unpack_from("<i", blob, 4)[0]
        if version != TILE_VERSION:
            raise ParseError(f"cannot parse navmesh {self.path}: tile {index} version {version}, expected {TILE_VERSION}")
        tx, ty, layer = struct.unpack_from("<iii", blob, 8)
        (
            poly_count,
            vert_count,
            max_links,
            detail_meshes,
            detail_verts,
            detail_tris,
            bv_nodes,
            off_count,
            off_base,
        ) = struct.unpack_from("<9i", blob, 24)
        climb = struct.unpack_from("<f", blob, 68)[0]
        for name, value in (
            ("polys", poly_count),
            ("verts", vert_count),
            ("links", max_links),
            ("detail meshes", detail_meshes),
            ("detail verts", detail_verts),
            ("detail tris", detail_tris),
            ("bv nodes", bv_nodes),
            ("off-mesh", off_count),
        ):
            if value < 0:
                raise ParseError(f"cannot parse navmesh {self.path}: tile {index} has a negative {name} count")
        expect = (
            align4(HEADER_BYTES)
            + align4(12 * vert_count)
            + align4(POLY_BYTES * poly_count)
            + align4(LINK_BYTES * max_links)
            + align4(DETAIL_BYTES * detail_meshes)
            + align4(12 * detail_verts)
            + align4(4 * detail_tris)
            + align4(BV_BYTES * bv_nodes)
            + align4(OFFMESH_BYTES * off_count)
        )
        if expect != len(blob):
            raise ParseError(
                f"cannot parse navmesh {self.path}: tile {index} payload is {len(blob)} bytes, Detour layout is {expect}"
            )
        cursor = align4(HEADER_BYTES)
        verts = [struct.unpack_from("<3f", blob, cursor + i * 12) for i in range(vert_count)]
        cursor += align4(12 * vert_count)
        polys: list[Poly] = []
        for poly_index in range(poly_count):
            base = cursor + poly_index * POLY_BYTES
            raw_verts = struct.unpack_from("<6H", blob, base + 4)
            raw_neis = struct.unpack_from("<6H", blob, base + 16)
            flags, vert_n, area_and_type = struct.unpack_from("<HBB", blob, base + 28)
            if vert_n > VERTS_PER_POLY:
                raise ParseError(f"cannot parse navmesh {self.path}: tile {index} poly {poly_index} has {vert_n} verts")
            poly = Poly()
            poly.tx = tx
            poly.ty = ty
            poly.index = poly_index
            poly.flags = flags
            poly.area = area_and_type & 0x3F
            poly.kind = "offmesh" if (area_and_type >> 6) == 1 else "ground"
            poly.neis = tuple(raw_neis[:vert_n])
            try:
                poly.verts = [verts[raw_verts[i]] for i in range(vert_n)]
            except IndexError as exc:
                raise ParseError(f"cannot parse navmesh {self.path}: tile {index} poly {poly_index} vertex index is out of range") from exc
            if poly.verts:
                xs = [v[0] for v in poly.verts]
                zs = [v[2] for v in poly.verts]
                poly.xmin, poly.xmax = min(xs), max(xs)
                poly.zmin, poly.zmax = min(zs), max(zs)
                for vx, vy, vz in poly.verts:
                    gx, gy, gz = vx, -vy, -vz
                    box = self.game_bbox
                    box[0], box[1], box[2] = min(box[0], gx), min(box[1], gy), min(box[2], gz)
                    box[3], box[4], box[5] = max(box[3], gx), max(box[4], gy), max(box[5], gz)
            poly.included = poly.kind == "ground" and vert_n >= 3 and passes_filter(flags)
            poly.linked = [False] * vert_n
            polys.append(poly)
        cursor += align4(POLY_BYTES * poly_count)
        cursor += align4(LINK_BYTES * max_links)
        details = []
        for _ in range(detail_meshes):
            vert_base, tri_base, dvert_n, dtri_n = struct.unpack_from("<IIBB", blob, cursor)
            details.append((vert_base, tri_base, dvert_n, dtri_n))
            cursor += DETAIL_BYTES
        cursor = align4(cursor) if detail_meshes == 0 else cursor
        # detail records are 12 bytes, so the cursor is already aligned; the layout skip is align4 of the section.
        # Recompute from the header so a short section cannot desync the rest. The size check above already
        # proved the sections tile the payload, and DETAIL_BYTES is a multiple of 4.
        detail_off = (
            align4(HEADER_BYTES)
            + align4(12 * vert_count)
            + align4(POLY_BYTES * poly_count)
            + align4(LINK_BYTES * max_links)
        )
        dvert_off = detail_off + align4(DETAIL_BYTES * detail_meshes)
        dtri_off = dvert_off + align4(12 * detail_verts)
        detail_positions = [struct.unpack_from("<3f", blob, dvert_off + i * 12) for i in range(detail_verts)]
        for poly_index, poly in enumerate(polys):
            if poly_index >= detail_meshes or poly.kind != "ground":
                continue
            vert_base, tri_base, _dvert_n, dtri_n = struct.unpack_from("<IIBB", blob, detail_off + poly_index * DETAIL_BYTES)
            for tri_index in range(dtri_n):
                i0, i1, i2, _flags = struct.unpack_from("<4B", blob, dtri_off + (tri_base + tri_index) * 4)
                try:
                    corners = []
                    for local in (i0, i1, i2):
                        if local < len(poly.verts):
                            corners.append(poly.verts[local])
                        else:
                            corners.append(detail_positions[vert_base + local - len(poly.verts)])
                except IndexError as exc:
                    raise ParseError(
                        f"cannot parse navmesh {self.path}: tile {index} poly {poly_index} detail vertex is out of range"
                    ) from exc
                poly.detail.append((corners[0], corners[1], corners[2]))
        off_off = dtri_off + align4(4 * detail_tris) + align4(BV_BYTES * bv_nodes)
        connections = []
        for conn_index in range(off_count):
            base = off_off + conn_index * OFFMESH_BYTES
            pos = struct.unpack_from("<6f", blob, base)
            rad, poly_index_c, con_flags, side = struct.unpack_from("<fHBB", blob, base + 24)
            connections.append((pos, rad, poly_index_c, side, bool(con_flags & OFFMESH_BIDIR)))
        del details, cursor
        tile = {
            "tx": tx,
            "ty": ty,
            "layer": layer,
            "climb": climb,
            "polys": polys,
            "off": connections,
            "portals": {direction: [] for direction in CARDINAL},
        }
        for poly in polys:
            if not poly.included:
                continue
            for edge, nei in enumerate(poly.neis):
                if nei & EXT_LINK:
                    direction = nei & 0xFF
                    if direction in tile["portals"] and nei == (EXT_LINK | direction):
                        va = poly.verts[edge]
                        vb = poly.verts[(edge + 1) % len(poly.verts)]
                        tile["portals"][direction].append((poly, edge, va, vb))
        self.tiles.append(tile)
        self.by_coord[(tx, ty)].append(tile)
        if off_base != poly_count - off_count or detail_meshes != poly_count - off_count:
            raise ParseError(
                f"cannot parse navmesh {self.path}: tile {index} off-mesh base {off_base} does not match {poly_count} polys and {off_count} links"
            )

    def link(self) -> None:
        gid = 0
        for tile in self.tiles:
            for poly in tile["polys"]:
                if poly.included:
                    poly.gid = gid
                    gid += 1
                    self.ground.append(poly)
        ground_uf = UnionFind(gid)
        for tile in self.tiles:
            for poly in tile["polys"]:
                if not poly.included:
                    continue
                for edge, nei in enumerate(poly.neis):
                    if nei == 0 or nei & EXT_LINK:
                        continue
                    other_index = nei - 1
                    if other_index < 0 or other_index >= len(tile["polys"]):
                        continue
                    other = tile["polys"][other_index]
                    if not other.included or other.gid == poly.gid:
                        continue
                    ground_uf.union(poly.gid, other.gid)
                    poly.linked[edge] = True
        for tile in self.tiles:
            for direction, (dx, dy) in DIR_DELTA.items():
                for other in self.by_coord.get((tile["tx"] + dx, tile["ty"] + dy), ()):
                    self._link_portals(ground_uf, tile, other, direction)
            for other in self.by_coord.get((tile["tx"], tile["ty"]), ()):
                if other is tile:
                    continue
                for direction in CARDINAL:
                    self._link_portals(ground_uf, tile, other, direction)
        full_uf = ground_uf.copy()
        for tile in self.tiles:
            for pos, rad, poly_index, _side, two_way in tile["off"]:
                if poly_index < 0 or poly_index >= len(tile["polys"]):
                    continue
                link_poly = tile["polys"][poly_index]
                if not passes_filter(link_poly.flags):
                    continue
                start = self._land(pos[0], pos[1], pos[2], rad, tile["climb"])
                end = self._land(pos[3], pos[4], pos[5], rad, tile["climb"])
                if start is None or end is None or start.gid == end.gid:
                    continue
                full_uf.union(start.gid, end.gid)
                self.drops.append((start.gid, end.gid))
                if two_way:
                    self.climbs.add((start.gid, end.gid))
        self.uf_ground = ground_uf
        self.uf_full = full_uf
        for poly in self.ground:
            root = ground_uf.find(poly.gid)
            for edge, linked in enumerate(poly.linked):
                if linked:
                    continue
                va = poly.verts[edge]
                vb = poly.verts[(edge + 1) % len(poly.verts)]
                ga = (va[0], -va[1], -va[2])
                gb = (vb[0], -vb[1], -vb[2])
                if math.hypot(ga[0] - gb[0], ga[2] - gb[2]) < 1e-3:
                    continue
                self.borders[root].append((ga, gb))

    def _link_portals(self, uf: UnionFind, tile: dict, other: dict, direction: int) -> None:
        opposite = (direction + 4) & 7
        for poly, edge, va, vb in tile["portals"][direction]:
            for opoly, oedge, vc, vd in other["portals"][opposite]:
                if portals_touch(va, vb, vc, vd, opposite, other["climb"]):
                    uf.union(poly.gid, opoly.gid)
                    poly.linked[edge] = True
                    opoly.linked[oedge] = True

    def _land(self, x: float, y: float, z: float, rad: float, climb: float) -> Poly | None:
        # dtNavMesh::findNearestPolyInTile: polygons whose box comes within (rad, climb, rad) of the point, the nearest one, and
        # then only if that point is within rad flat. The floor itself may be farther than climb in height.
        best: Poly | None = None
        best_d = math.inf
        best_flat = math.inf
        tx = math.floor((x - self.orig[0]) / self.tile_w)
        ty = math.floor((z - self.orig[2]) / self.tile_h)
        for oy in range(-1, 2):
            for ox in range(-1, 2):
                for tile in self.by_coord.get((tx + ox, ty + oy), ()):
                    for poly in tile["polys"]:
                        if not poly.included:
                            continue
                        if x < poly.xmin - rad or x > poly.xmax + rad or z < poly.zmin - rad or z > poly.zmax + rad:
                            continue
                        heights = [vert[1] for vert in poly.verts]
                        if y < min(heights) - climb or y > max(heights) + climb:
                            continue
                        height = poly_height(poly, x, z)
                        if height is None:
                            flat, height = boundary_height(poly, x, z)
                            if height is None:
                                continue
                            gap = flat * flat + (height - y) ** 2
                        else:
                            flat = 0.0
                            gap = max(0.0, abs(height - y) - climb) ** 2
                        if gap < best_d:
                            best, best_d, best_flat = poly, gap, flat
        return best if best_flat <= rad else None

    def tile_of(self, game_x: float, game_z: float) -> tuple[int, int]:
        return (
            math.floor((game_x - self.orig[0]) / self.tile_w),
            math.floor((-game_z - self.orig[2]) / self.tile_h),
        )

    def hits_at(self, game_x: float, game_z: float) -> list[dict]:
        dx, dz = game_x, -game_z
        tx, ty = self.tile_of(game_x, game_z)
        hits = []
        seen: set[int] = set()
        for oy in range(-1, 2):
            for ox in range(-1, 2):
                for tile in self.by_coord.get((tx + ox, ty + oy), ()):
                    for poly in tile["polys"]:
                        if poly.kind != "ground" or poly.gid in seen:
                            continue
                        if dx < poly.xmin - 0.05 or dx > poly.xmax + 0.05 or dz < poly.zmin - 0.05 or dz > poly.zmax + 0.05:
                            continue
                        height = poly_height(poly, dx, dz)
                        if height is None:
                            continue
                        seen.add(poly.gid if poly.gid >= 0 else id(poly))
                        hits.append(_hit(poly, -height, 0.0))
        hits.sort(key=lambda hit: hit["y"])
        return hits

    def nearest(self, game_x: float, game_z: float, radius: float) -> dict | None:
        dx, dz = game_x, -game_z
        best = None
        best_d = radius
        for poly in self.ground:
            if dx < poly.xmin - radius or dx > poly.xmax + radius or dz < poly.zmin - radius or dz > poly.zmax + radius:
                continue
            height = poly_height(poly, dx, dz)
            if height is None:
                dist, height = boundary_height(poly, dx, dz)
                if height is None or dist > radius or dist >= best_d:
                    continue
            else:
                dist = 0.0
                if dist >= best_d:
                    continue
            best_d = dist
            best = _hit(poly, -height, dist)
        return best

    def floor_near(self, game_x: float, game_z: float, game_y: float, radius: float) -> dict | None:
        """The walkable polygon whose floor is nearest game_y: at the point, else within radius when none there fits."""
        here = [hit for hit in self.hits_at(game_x, game_z) if hit["included"]]
        best = min(here, key=lambda hit: abs(hit["y"] - game_y), default=None)
        if best is not None and abs(best["y"] - game_y) <= SAME_FLOOR:
            return best
        dx, dz = game_x, -game_z
        score = math.inf if best is None else abs(best["y"] - game_y)
        for poly in self.ground:
            if not poly.included:
                continue
            if dx < poly.xmin - radius or dx > poly.xmax + radius or dz < poly.zmin - radius or dz > poly.zmax + radius:
                continue
            if poly_height(poly, dx, dz) is not None:
                continue
            dist, height = boundary_height(poly, dx, dz)
            if height is None or dist > radius:
                continue
            total = abs(-height - game_y) + dist
            if total < score:
                score = total
                best = _hit(poly, -height, dist)
        return best

    def root(self, gid: int, which: str) -> int:
        uf = self.uf_ground if which == "ground" else self.uf_full
        assert uf is not None
        return uf.find(gid)

    def stats(self, gid: int, which: str) -> dict:
        root = self.root(gid, which)
        key = (which, root)
        cached = self._stats.get(key)
        if cached is not None:
            return cached
        zs: list[float] = []
        count = 0
        box = [math.inf, math.inf, math.inf, -math.inf, -math.inf, -math.inf]
        bands: dict[int, int] = defaultdict(int)
        uf = self.uf_ground if which == "ground" else self.uf_full
        assert uf is not None
        for poly in self.ground:
            if uf.find(poly.gid) != root:
                continue
            count += 1
            sx = sy = sz = 0.0
            for vx, vy, vz in poly.verts:
                gx, gy, gz = vx, -vy, -vz
                sx += gx
                sy += gy
                sz += gz
                box[0], box[1], box[2] = min(box[0], gx), min(box[1], gy), min(box[2], gz)
                box[3], box[4], box[5] = max(box[3], gx), max(box[4], gy), max(box[5], gz)
            n = len(poly.verts)
            cz = sz / n
            zs.append(cz)
            bands[math.floor(cz / 100.0) * 100] += 1
        zs.sort()
        drops = 0
        if which == "full":
            for left, right in self.drops:
                if self.uf_full is not None and self.uf_full.find(left) == root:
                    drops += 1
        else:
            # Drops whose both ends sit on this ground island (they do not leave it).
            for left, right in self.drops:
                if self.uf_ground is not None and self.uf_ground.find(left) == root and self.uf_ground.find(right) == root:
                    drops += 1
        info = {
            "root": root,
            "count": count,
            "bbox": box,
            "zs": zs,
            "bands": dict(sorted(bands.items())),
            "drops": drops,
            "borders": len(self.borders.get(root, ())) if which == "ground" else 0,
        }
        self._stats[key] = info
        return info


def _hit(poly: Poly, game_y: float, distance: float) -> dict:
    return {
        "y": game_y,
        "flags": poly.flags,
        "area": poly.area,
        "tx": poly.tx,
        "ty": poly.ty,
        "index": poly.index,
        "gid": poly.gid,
        "included": poly.included,
        "distance": distance,
        "poly": poly,
    }


def poly_height(poly: Poly, x: float, z: float) -> float | None:
    for tri in poly.detail:
        height = closest_height(x, z, tri[0], tri[1], tri[2])
        if height is not None:
            return height
    verts = poly.verts
    for index in range(1, len(verts) - 1):
        height = closest_height(x, z, verts[0], verts[index], verts[index + 1])
        if height is not None:
            return height
    return None


def boundary_height(poly: Poly, x: float, z: float) -> tuple[float, float | None]:
    best_d = math.inf
    best_h = None
    verts = poly.verts
    for index, va in enumerate(verts):
        vb = verts[(index + 1) % len(verts)]
        abx, abz = vb[0] - va[0], vb[2] - va[2]
        length2 = abx * abx + abz * abz
        if length2 < 1e-12:
            t = 0.0
        else:
            t = min(1.0, max(0.0, ((x - va[0]) * abx + (z - va[2]) * abz) / length2))
        px, pz = va[0] + abx * t, va[2] + abz * t
        dist = math.hypot(x - px, z - pz)
        if dist < best_d:
            best_d = dist
            best_h = va[1] + (vb[1] - va[1]) * t
    if best_h is None:
        return math.inf, None
    return best_d, best_h


def load_xi(path: str, blob: bytes | None = None) -> XiMesh:
    raw = blob if blob is not None else Path(path).read_bytes()
    try:
        data = zlib.decompress(raw)
    except zlib.error as exc:
        raise ParseError(f"cannot parse ximesh {path}: zlib decompression failed ({exc})") from exc
    if len(data) > 64 * 1024 * 1024:
        raise ParseError(f"cannot parse ximesh {path}: decompressed data exceeds 64MB")
    if len(data) < 20:
        raise ParseError(f"cannot parse ximesh {path}: decompressed file is smaller than the header")
    grid_w, grid_h = struct.unpack_from("<HH", data, 0)
    if grid_w == 0 or grid_h == 0:
        raise ParseError(f"cannot parse ximesh {path}: invalid grid {grid_w}x{grid_h}")
    cell_count = grid_w * grid_h
    if len(data) < 20 + cell_count * 4:
        raise ParseError(f"cannot parse ximesh {path}: cell offset table is truncated")
    mesh = XiMesh(path, grid_w, grid_h)
    blocks: dict[int, tuple] = {}
    places: dict[int, tuple] = {}
    pair_tris: dict[tuple[int, int], list[int]] = {}
    for cell_index in range(cell_count):
        cell_off = struct.unpack_from("<I", data, 20 + cell_index * 4)[0]
        if cell_off == 0:
            continue
        if cell_off + 6 > len(data):
            raise ParseError(f"cannot parse ximesh {path}: cell {cell_index} offset {cell_off} is out of range")
        _reserved, entry_count = struct.unpack_from("<IH", data, cell_off)
        entries = cell_off + 6
        if entries + entry_count * 8 > len(data):
            raise ParseError(f"cannot parse ximesh {path}: cell {cell_index} entries run past the end of the file")
        tri_ids: list[int] = []
        for entry_index in range(entry_count):
            block_off, place_off = struct.unpack_from("<II", data, entries + entry_index * 8)
            try:
                block = blocks.get(block_off)
                if block is None:
                    block = _read_block(data, block_off, path)
                    blocks[block_off] = block
                place = places.get(place_off)
                if place is None:
                    place = _read_place(data, place_off, path)
                    places[place_off] = place
            except ParseError:
                raise
            key = (block_off, place_off)
            ids = pair_tris.get(key)
            if ids is None:
                ids = mesh.add_block(block, place)
                pair_tris[key] = ids
            tri_ids.extend(ids)
        if tri_ids:
            mesh.cells[cell_index] = tri_ids
    mesh.block_count = len(blocks)
    mesh.place_count = len(places)
    return mesh


def _read_block(data: bytes, offset: int, path: str) -> tuple:
    if offset + 8 > len(data):
        raise ParseError(f"cannot parse ximesh {path}: block at {offset} is truncated")
    vert_count, tri_count, _barrier, _pad = struct.unpack_from("<HHHH", data, offset)
    vert_off = offset + 8
    vert_bytes = vert_count * 12
    if vert_off + vert_bytes > len(data):
        raise ParseError(f"cannot parse ximesh {path}: block at {offset} vertices are truncated")
    index_off = align4(vert_off + vert_bytes)
    index_bytes = tri_count * 6
    if index_off + index_bytes > len(data):
        raise ParseError(f"cannot parse ximesh {path}: block at {offset} indices are truncated")
    meta_off = align4(index_off + index_bytes)
    if meta_off + tri_count > len(data):
        raise ParseError(f"cannot parse ximesh {path}: block at {offset} triangle meta is truncated")
    verts = struct.unpack_from(f"<{vert_count * 3}f", data, vert_off) if vert_count else ()
    indices = struct.unpack_from(f"<{tri_count * 3}H", data, index_off) if tri_count else ()
    metas = data[meta_off : meta_off + tri_count]
    for index in indices:
        if index >= vert_count:
            raise ParseError(f"cannot parse ximesh {path}: block at {offset} index {index} is out of range")
    return verts, indices, metas


def _read_place(data: bytes, offset: int, path: str) -> tuple:
    if offset + 52 > len(data):
        raise ParseError(f"cannot parse ximesh {path}: placement at {offset} is truncated")
    rotation = struct.unpack_from("<9f", data, offset + 4)
    translation = struct.unpack_from("<3f", data, offset + 40)
    return rotation, translation


class XiMesh:
    def __init__(self, path: str, grid_w: int, grid_h: int) -> None:
        self.path = path
        self.grid_w = grid_w
        self.grid_h = grid_h
        self.cells: dict[int, list[int]] = {}
        self.tris: list[tuple] = []
        self.block_count = 0
        self.place_count = 0
        self.barrier_tris = 0
        self.cache: dict[tuple[float, float], list[Floor]] = {}

    def add_block(self, block: tuple, place: tuple) -> list[int]:
        verts, indices, metas = block
        rotation, translation = place
        ids = []
        for tri_index, meta in enumerate(metas):
            i0, i1, i2 = indices[tri_index * 3 : tri_index * 3 + 3]
            corners = []
            for local in (i0, i1, i2):
                vx, vy, vz = verts[local * 3 : local * 3 + 3]
                corners.append(_transform(rotation, translation, vx, vy, vz))
            (x0, y0, z0), (x1, y1, z1), (x2, y2, z2) = corners
            material = meta & 0x0F
            barrier = (meta >> 4) & 1 == 1
            tri = (
                x0, y0, z0, x1, y1, z1, x2, y2, z2,
                min(x0, x1, x2), max(x0, x1, x2),
                min(y0, y1, y2), max(y0, y1, y2),
                min(z0, z1, z2), max(z0, z1, z2),
                material, barrier,
            )
            ids.append(len(self.tris))
            self.tris.append(tri)
            if barrier:
                self.barrier_tris += 1
        return ids

    def floors_at(self, x: float, z: float) -> list[Floor]:
        key = (round(x, 3), round(z, 3))
        cached = self.cache.get(key)
        if cached is not None:
            return cached
        cx = math.floor(x / CELL) + self.grid_w // 2
        cz = math.floor(z / CELL) + self.grid_h // 2
        seen: set[int] = set()
        found: list[tuple[float, int, bool]] = []
        for dz in (-1, 0, 1):
            row = cz + dz
            if row < 0 or row >= self.grid_h:
                continue
            for dx in (-1, 0, 1):
                col = cx + dx
                if col < 0 or col >= self.grid_w:
                    continue
                for tri_index in self.cells.get(row * self.grid_w + col, ()):
                    if tri_index in seen:
                        continue
                    seen.add(tri_index)
                    tri = self.tris[tri_index]
                    if x < tri[9] - 1e-4 or x > tri[10] + 1e-4 or z < tri[13] - 1e-4 or z > tri[14] + 1e-4:
                        continue
                    height = closest_height(x, z, (tri[0], tri[1], tri[2]), (tri[3], tri[4], tri[5]), (tri[6], tri[7], tri[8]))
                    if height is None:
                        continue
                    found.append((height, tri[15], bool(tri[16])))
        found.sort()
        floors: list[Floor] = []
        for height, material, barrier in found:
            if floors and abs(height - floors[-1].y) <= 0.05:
                floors[-1].materials.add(material)
                floors[-1].barrier = floors[-1].barrier and barrier
                continue
            floors.append(Floor(height, material, barrier))
        self.cache[key] = floors
        return floors

    def walkable_at(self, x: float, z: float) -> list[Floor]:
        return [floor for floor in self.floors_at(x, z) if not floor.barrier]

    def ray_blocked(self, x1: float, y1: float, z1: float, x2: float, y2: float, z2: float) -> bool:
        # Lifted above the floor (game y grows downward) so the ground itself is not a wall.
        ay, by = y1 - RAY_LIFT, y2 - RAY_LIFT
        dx, dy, dz = x2 - x1, by - ay, z2 - z1
        minx, maxx = (x1, x2) if x1 <= x2 else (x2, x1)
        minz, maxz = (z1, z2) if z1 <= z2 else (z2, z1)
        miny, maxy = (ay, by) if ay <= by else (by, ay)
        cx0 = math.floor(minx / CELL) + self.grid_w // 2
        cx1 = math.floor(maxx / CELL) + self.grid_w // 2
        cz0 = math.floor(minz / CELL) + self.grid_h // 2
        cz1 = math.floor(maxz / CELL) + self.grid_h // 2
        seen: set[int] = set()
        for row in range(cz0 - 1, cz1 + 2):
            if row < 0 or row >= self.grid_h:
                continue
            for col in range(cx0 - 1, cx1 + 2):
                if col < 0 or col >= self.grid_w:
                    continue
                for tri_index in self.cells.get(row * self.grid_w + col, ()):
                    if tri_index in seen:
                        continue
                    seen.add(tri_index)
                    tri = self.tris[tri_index]
                    if tri[10] < minx or tri[9] > maxx or tri[14] < minz or tri[13] > maxz:
                        continue
                    if tri[12] < miny - 0.05 or tri[11] > maxy + 0.05:
                        continue
                    if segment_hits(
                        x1, ay, z1, dx, dy, dz,
                        (tri[0], tri[1], tri[2]),
                        (tri[3], tri[4], tri[5]),
                        (tri[6], tri[7], tri[8]),
                    ):
                        return True
        return False


def _transform(rotation: tuple[float, ...], translation: tuple[float, ...], x: float, y: float, z: float) -> tuple[float, float, float]:
    return (
        rotation[0] * x + rotation[3] * y + rotation[6] * z + translation[0],
        rotation[1] * x + rotation[4] * y + rotation[7] * z + translation[1],
        rotation[2] * x + rotation[5] * y + rotation[8] * z + translation[2],
    )


def nav_heights(nav: NavMesh, x: float, z: float) -> list[dict]:
    return [hit for hit in nav.hits_at(x, z) if hit["included"]]


def hint_y(nav: NavMesh | None, x: float, z: float, near: float | None) -> float | None:
    if near is not None:
        return near
    if nav is None:
        return None
    hits = nav_heights(nav, x, z)
    if not hits:
        return None
    return hits[0]["y"]


def pick_floor(floors: list[Floor], hint: float | None) -> Floor | None:
    walkable = [floor for floor in floors if not floor.barrier]
    if not walkable:
        return None
    if hint is None:
        return walkable[0]
    return min(walkable, key=lambda floor: abs(floor.y - hint))


def server_pick(floors: list[Floor], near: float) -> Floor | None:
    # XiMeshImpl::query: closest surface at or below the point. Y grows downward,
    # so that is the smallest y that is still >= near - 0.01.
    choices = [floor for floor in floors if floor.y >= near - 0.01]
    if not choices:
        return None
    return min(choices, key=lambda floor: floor.y)


def sample_segment(
    xi: XiMesh,
    nav: NavMesh | None,
    x1: float,
    z1: float,
    x2: float,
    z2: float,
    step: float,
    near: float | None,
) -> list[dict]:
    dist = math.hypot(x2 - x1, z2 - z1)
    if step <= 0:
        raise SystemExit("mesh-profile: --step must be positive")
    count = 1 if dist < 1e-6 else int(math.ceil(dist / step)) + 1
    if count > MAX_SAMPLES:
        raise SystemExit(f"mesh-profile: {count} samples exceeds {MAX_SAMPLES}; increase --step")
    samples = []
    layer: float | None = None
    prev_y: float | None = None
    prev_s = 0.0
    steps = 0 if dist < 1e-6 else max(1, int(math.ceil(dist / step)))
    for index in range(steps + 1):
        s = dist if index == steps else min(dist, index * step)
        t = 0.0 if dist < 1e-6 else s / dist
        x = x1 + (x2 - x1) * t
        z = z1 + (z2 - z1) * t
        floors = xi.floors_at(x, z)
        hits = nav_heights(nav, x, z) if nav is not None else []
        nav_y = hits[0]["y"] if hits else None
        if layer is None and index == 0:
            layer = near if near is not None else nav_y
        chosen = pick_floor(floors, layer if layer is not None else nav_y)
        dy = None
        ds = s - prev_s
        if chosen is not None and prev_y is not None and ds > 1e-6:
            dy = chosen.y - prev_y
        samples.append(
            {
                "s": s,
                "x": x,
                "z": z,
                "floors": floors,
                "chosen": chosen,
                "nav": hits,
                "dy": dy,
                "ds": ds,
            }
        )
        prev_s = s
        if chosen is not None:
            prev_y = chosen.y
            layer = chosen.y
        else:
            prev_y = None
    return samples


def summarise(samples: list[dict]) -> dict:
    missing_floor = []
    missing_nav = []
    steep = []
    water = 0
    run_f = None
    run_n = None
    prev = None
    for sample in samples:
        if sample["chosen"] is None:
            if run_f is None:
                run_f = sample
        elif run_f is not None:
            missing_floor.append((run_f, prev, sample))
            run_f = None
        if not sample["nav"]:
            if run_n is None:
                run_n = sample
        elif run_n is not None:
            missing_nav.append((run_n, prev, sample))
            run_n = None
        if sample["chosen"] is not None and sample["chosen"].water():
            water += 1
        if sample["dy"] is not None and sample["ds"] > 1e-6 and abs(sample["dy"]) / sample["ds"] > SLOPE_PER_YALM + 1e-4:
            steep.append(sample)
        prev = sample
    if run_f is not None:
        missing_floor.append((run_f, prev, None))
    if run_n is not None:
        missing_nav.append((run_n, prev, None))
    return {"missing_floor": missing_floor, "missing_nav": missing_nav, "steep": steep, "water": water}


def format_run(kind: str, run: tuple) -> str:
    start, last, after = run
    end_s = last["s"] if last is not None else start["s"]
    if after is None:
        return f"{kind}: s={f2(start['s'])}..{f2(end_s)} reaches the end of the segment"
    return (
        f"{kind}: samples s={f2(start['s'])}..{f2(end_s)}, "
        f"open between floors at s={f2(start['s'] - start['ds']) if start['ds'] else f2(start['s'])} "
        f"and s={f2(after['s'])} ({f2(after['s'] - (start['s'] - start['ds']))} yalms)"
    )


def print_samples(samples: list[dict], near: float | None) -> None:
    for sample in samples:
        marks = []
        if sample["chosen"] is None:
            floor_text = "MISSING"
            marks.append("missing-floor")
        else:
            parts = []
            query = server_pick(sample["floors"], near) if near is not None else None
            for floor in sample["floors"]:
                tag = floor.name()
                if query is not None and abs(floor.y - query.y) <= 0.05 and floor.barrier == query.barrier:
                    tag += "/query"
                parts.append(f"{f2(floor.y)} {tag}")
            floor_text = ",".join(parts)
        if sample["nav"]:
            nav_text = ",".join(
                f"{f2(hit['y'])}/{flag_names(hit['flags'])}/area={hit['area']}" for hit in sample["nav"]
            )
        else:
            nav_text = "MISSING"
            marks.append("missing-nav")
        dy = "n/a" if sample["dy"] is None else f2(sample["dy"])
        mark = f" ** {'+'.join(marks)}" if marks else ""
        if sample["dy"] is not None and sample["ds"] > 1e-6 and abs(sample["dy"]) / sample["ds"] > SLOPE_PER_YALM + 1e-4:
            mark += " ** steep"
        print(
            f"s={f2(sample['s'])} x={f2(sample['x'])} z={f2(sample['z'])} "
            f"floors={floor_text} nav={nav_text} dy={dy}{mark}"
        )


def print_summary(samples: list[dict]) -> None:
    info = summarise(samples)
    length = samples[-1]["s"] if samples else 0.0
    print(f"summary: length={f2(length)} samples={len(samples)}")
    if not info["missing_floor"]:
        print("missing floor: none")
    for run in info["missing_floor"]:
        print(format_run("missing floor", run))
    if not info["missing_nav"]:
        print("missing nav: none")
    for run in info["missing_nav"]:
        print(format_run("missing nav", run))
    if info["steep"]:
        first = info["steep"][0]
        ratio = abs(first["dy"]) / first["ds"]
        print(f"steep steps: {len(info['steep'])} first at s={f2(first['s'])} {f2(ratio)} y/yalm")
    else:
        print("steep steps: none")
    print(f"water samples: {info['water']}")


def component_lines(nav: NavMesh, hit: dict) -> list[str]:
    lines = []
    if not hit["included"]:
        lines.append(
            f"poly tile=({hit['tx']},{hit['ty']}) index={hit['index']} y={f2(hit['y'])} "
            f"flags={flag_names(hit['flags'])} area={hit['area']} is not walkable"
        )
        return lines
    ground = nav.stats(hit["gid"], "ground")
    full = nav.stats(hit["gid"], "full")
    same = nav.root(hit["gid"], "ground") == nav.root(hit["gid"], "full") or ground["count"] == full["count"]
    # Roots differ by construction (two union-finds). Compare membership via counts only when the
    # drop links do not merge this island with another: the pathfinder id matches the ground id's
    # membership when every ground poly in the full component is this ground component.
    merged = full["count"] != ground["count"]
    lines.append(
        f"poly tile=({hit['tx']},{hit['ty']}) index={hit['index']} y={f2(hit['y'])} "
        f"flags={flag_names(hit['flags'])} area={hit['area']}"
    )
    lines.append(
        f"ground component root={ground['root']} polys={ground['count']} border_edges={ground['borders']} "
        f"internal_drops={ground['drops']}"
    )
    lines.append(
        f"pathfinder component root={full['root']} polys={full['count']} drops_in_component={full['drops']} "
        f"merged_by_drops={'yes' if merged else 'no'}"
    )
    _ = same
    lines.extend(_box_lines(ground))
    return lines


def _box_lines(info: dict) -> list[str]:
    box = info["bbox"]
    if info["count"] == 0:
        return ["bbox: empty"]
    lines = [
        f"bbox x=[{f2(box[0])}, {f2(box[3])}] y=[{f2(box[1])}, {f2(box[4])}] (smaller y is up) z=[{f2(box[2])}, {f2(box[5])}]",
    ]
    zs = info["zs"]
    if zs:
        def pct(p: float) -> float:
            index = min(len(zs) - 1, max(0, int(round(p * (len(zs) - 1)))))
            return zs[index]

        lines.append(
            f"centroid z: min={f2(zs[0])} p05={f2(pct(0.05))} median={f2(pct(0.5))} p95={f2(pct(0.95))} max={f2(zs[-1])}"
        )
    band_text = " ".join(f"{lo}:{count}" for lo, count in info["bands"].items())
    lines.append(f"z bands of 100 (by polygon count): {band_text}")
    return lines


def print_used_floor(nav: NavMesh, which: str, x: float, z: float, y: float | None, radius: float) -> dict | None:
    """One line for a point given with a height: the navmesh floor used and the others there. Silent without one."""
    if y is None:
        return None
    hit = nav.floor_near(x, z, y, radius)
    there = ", ".join(f2(other["y"]) for other in nav.hits_at(x, z) if other["included"]) or "none"
    if hit is None:
        print(f"{which} height y={f2(y)}: no walkable floor within {f2(radius)} yalms (floors at the point: {there})")
        return None
    info = nav.stats(hit["gid"], "ground")
    beside = "" if hit["distance"] == 0.0 else f", {f2(hit['distance'])} yalms beside the point"
    print(
        f"{which} height y={f2(y)}: used floor y={f2(hit['y'])} ({f2(abs(hit['y'] - y))} off{beside}), ground component "
        f"root={info['root']} polys={info['count']} (floors at the point: {there})"
    )
    return hit


def print_used_ground(xi: XiMesh, which: str, x: float, z: float, y: float | None) -> None:
    """The same for the collision floors that --profile and --cross walk on."""
    if y is None:
        return
    floors = xi.floors_at(x, z)
    there = ", ".join(f2(floor.y) for floor in floors) or "none"
    chosen = pick_floor(floors, y)
    used = "no floor" if chosen is None else f"used floor y={f2(chosen.y)} ({f2(abs(chosen.y - y))} off)"
    print(f"{which} height y={f2(y)}: {used} (collision floors at the point: {there})")


def print_island(nav: NavMesh, x: float, z: float, y: float | None = None) -> None:
    print(f"== island {label_at(x, z, y)} ==")
    if y is not None:
        chosen = print_used_floor(nav, "point", x, z, y, SNAP_REPORT)
        if chosen is not None:
            for line in component_lines(nav, chosen):
                print(line)
        return
    hits = nav.hits_at(x, z)
    inside = [hit for hit in hits if hit["distance"] == 0.0]
    if inside:
        print(f"on navmesh: yes ({len(inside)} polygon{'s' if len(inside) != 1 else ''})")
        for hit in inside:
            for line in component_lines(nav, hit):
                print(line)
        return
    nearest = nav.nearest(x, z, SNAP_REPORT)
    if nearest is None:
        print(f"on navmesh: no polygon within {f2(SNAP_REPORT)} yalms")
        return
    if nearest["distance"] <= SNAP_ON and nearest["included"]:
        print(f"on navmesh: snapped {f2(nearest['distance'])} yalms (server small extent is {f2(SNAP_ON)})")
        for line in component_lines(nav, nearest):
            print(line)
        return
    print(
        f"on navmesh: no. nearest walkable polygon is {f2(nearest['distance'])} yalms away "
        f"at y={f2(nearest['y'])} tile=({nearest['tx']},{nearest['ty']}) poly={nearest['index']}"
    )


class Walk:
    __slots__ = ("ok", "reason", "length", "worst", "worst_at", "waypoints", "water", "frontier", "reachable", "straight")

    def __init__(self) -> None:
        self.ok = False
        self.reason = ""
        self.length = 0.0
        self.worst = 0.0
        self.worst_at = None
        self.waypoints: list[tuple[float, float, float]] = []
        self.water = False
        self.frontier = None
        self.reachable = 0
        self.straight = ""


def _cell_floors(xi: XiMesh, ix: int, iz: int, hint: float | None) -> list[Floor]:
    floors = xi.walkable_at(float(ix), float(iz))
    if hint is None:
        return floors
    band = [floor for floor in floors if abs(floor.y - hint) <= FLOOR_BAND]
    return band if band else floors


def _step_ok(y1: float, y2: float, dist: float) -> bool:
    return abs(y2 - y1) <= SLOPE_PER_YALM * dist + 1e-4


def _midpoint_ok(xi: XiMesh, x1: float, z1: float, y1: float, x2: float, z2: float, y2: float) -> bool:
    dist = math.hypot(x2 - x1, z2 - z1)
    if dist < 1e-6:
        return True
    expect = (y1 + y2) * 0.5
    tol = SLOPE_PER_YALM * (dist * 0.5) + MID_SLACK
    for floor in xi.walkable_at((x1 + x2) * 0.5, (z1 + z2) * 0.5):
        if abs(floor.y - expect) <= tol:
            return True
    return False


def walk_between(
    xi: XiMesh,
    nav: NavMesh | None,
    x1: float,
    z1: float,
    x2: float,
    z2: float,
    margin: float,
    near: float | None,
    limit: int,
    near_b: float | None = None,
) -> Walk:
    result = Walk()
    samples = sample_segment(xi, nav, x1, z1, x2, z2, 1.0, near)
    bits = []
    info = summarise(samples)
    if info["missing_floor"]:
        bits.append(format_run("straight missing floor", info["missing_floor"][0]))
    else:
        bits.append("straight missing floor: none")
    if info["steep"]:
        bits.append(f"straight steep steps: {len(info['steep'])}")
    else:
        bits.append("straight steep steps: none")
    result.straight = "; ".join(bits)
    hint_a = hint_y(nav, x1, z1, near)
    hint_b = hint_y(nav, x2, z2, near if near_b is None else near_b)
    ax, az = lattice(x1), lattice(z1)
    bx, bz = lattice(x2), lattice(z2)
    start_floors = _cell_floors(xi, ax, az, hint_a)
    if not start_floors:
        # A lattice point can sit just off a triangle the exact point still hits.
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                if math.hypot(dx, dz) > 1.5:
                    continue
                start_floors = _cell_floors(xi, ax + dx, az + dz, hint_a)
                if start_floors:
                    ax += dx
                    az += dz
                    break
            if start_floors:
                break
    goal_floors = _cell_floors(xi, bx, bz, hint_b)
    if not goal_floors:
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                goal_floors = _cell_floors(xi, bx + dx, bz + dz, hint_b)
                if goal_floors and math.hypot((bx + dx) - x2, (bz + dz) - z2) <= 1.5:
                    bx += dx
                    bz += dz
                    break
            else:
                continue
            break
    if not start_floors:
        result.reason = "no collision floor at A"
        return result
    if not goal_floors:
        result.reason = "no collision floor at B"
    minx = min(ax, bx) - int(math.ceil(margin))
    maxx = max(ax, bx) + int(math.ceil(margin))
    minz = min(az, bz) - int(math.ceil(margin))
    maxz = max(az, bz) + int(math.ceil(margin))
    goal_ys = {round(floor.y, 2) for floor in goal_floors}
    start_states = []
    for index, floor in enumerate(start_floors):
        start_states.append((ax, az, index, floor.y, floor.water()))
    heap: list[tuple[float, int, int, int, int]] = []
    gscore: dict[tuple[int, int, int], float] = {}
    parent: dict[tuple[int, int, int], tuple] = {}
    water_at: dict[tuple[int, int, int], bool] = {}
    seq = 0
    best_frontier = (math.hypot(ax - bx, az - bz), ax, az, start_states[0][3])
    for index, (_sx, _sz, _fi, fy, water) in enumerate(start_states):
        state = (ax, az, index)
        gscore[state] = 0.0
        water_at[state] = water
        parent[state] = None
        heapq.heappush(heap, (math.hypot(ax - bx, az - bz), seq, ax, az, index))
        seq += 1
        _ = fy
    reached = None
    popped = 0
    walls: dict[tuple, bool] = {}
    while heap:
        _f, _seq, ix, iz, fi = heapq.heappop(heap)
        state = (ix, iz, fi)
        popped += 1
        if popped > limit:
            result.reason = (result.reason + "; " if result.reason else "") + f"search stopped at {limit} states"
            break
        gy = parent_y(parent, state, start_states)
        dist_goal = math.hypot(ix - bx, iz - bz)
        if dist_goal < best_frontier[0]:
            best_frontier = (dist_goal, ix, iz, gy)
        if (ix, iz) == (bx, bz) and any(abs(gy - goal) <= 0.15 for goal in goal_ys):
            reached = state
            break
        if gscore.get(state, math.inf) < _f - math.hypot(ix - bx, iz - bz) - 1e-6:
            continue
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                if dx == 0 and dz == 0:
                    continue
                jx, jz = ix + dx, iz + dz
                if jx < minx or jx > maxx or jz < minz or jz > maxz:
                    continue
                dist = math.hypot(dx, dz)
                floors = xi.walkable_at(float(jx), float(jz))
                for nfi, floor in enumerate(floors):
                    if not _step_ok(gy, floor.y, dist):
                        continue
                    if not _midpoint_ok(xi, float(ix), float(iz), gy, float(jx), float(jz), floor.y):
                        continue
                    ray_key = wall_key(ix, iz, gy, jx, jz, floor.y)
                    blocked = walls.get(ray_key)
                    if blocked is None:
                        blocked = xi.ray_blocked(float(ix), gy, float(iz), float(jx), floor.y, float(jz))
                        walls[ray_key] = blocked
                    if blocked:
                        continue
                    nstate = (jx, jz, nfi)
                    ng = gscore[state] + dist
                    if ng + 1e-6 >= gscore.get(nstate, math.inf):
                        continue
                    gscore[nstate] = ng
                    parent[nstate] = (state, floor.y)
                    water_at[nstate] = water_at[state] or floor.water()
                    heapq.heappush(heap, (ng + math.hypot(jx - bx, jz - bz), seq, jx, jz, nfi))
                    seq += 1
    result.reachable = len(gscore)
    result.frontier = (best_frontier[1], best_frontier[3], best_frontier[2], best_frontier[0])
    if reached is None:
        if not result.reason:
            result.reason = "no path inside the margin"
        return result
    grid = reconstruct(parent, reached, start_states)
    result.ok = True
    result.reason = ""
    result.water = water_at.get(reached, False)
    length = 0.0
    worst = 0.0
    worst_at = None
    for left, right in zip(grid, grid[1:]):
        dist = math.hypot(right[0] - left[0], right[2] - left[2])
        dy = right[1] - left[1]
        length += dist
        if dist > 1e-6 and abs(dy) / dist > worst:
            worst = abs(dy) / dist
            worst_at = (left, right, dy, dist)
    result.length = length
    result.worst = worst
    result.worst_at = worst_at
    result.waypoints = pull_path(xi, grid)
    return result


def parent_y(parent: dict, state: tuple, starts: list[tuple]) -> float:
    record = parent.get(state)
    if record is None:
        for sx, sz, fi, fy, _water in starts:
            if (sx, sz, fi) == state:
                return fy
        return starts[0][3]
    return record[1]


def reconstruct(parent: dict, state: tuple, starts: list[tuple]) -> list[tuple[float, float, float]]:
    chain = []
    cursor = state
    while cursor is not None:
        record = parent.get(cursor)
        y = parent_y(parent, cursor, starts)
        chain.append((float(cursor[0]), y, float(cursor[1])))
        cursor = None if record is None else record[0]
    chain.reverse()
    return chain


def wall_key(ix: int, iz: int, y1: float, jx: int, jz: int, y2: float) -> tuple:
    left = (ix, iz, round(y1, 2))
    right = (jx, jz, round(y2, 2))
    return (left, right) if left <= right else (right, left)


def pull_path(xi: XiMesh, grid: list[tuple[float, float, float]]) -> list[tuple[float, float, float]]:
    if len(grid) <= 2:
        return grid
    if len(grid) > 2500:
        return corners_of(grid)
    out = [grid[0]]
    index = 0
    while index < len(grid) - 1:
        farthest = index + 1
        # Far jumps are checked first so a straight ramp collapses to its endpoints.
        jump = len(grid) - 1
        while jump > index + 1:
            if line_clear(xi, grid[index], grid[jump]):
                farthest = jump
                break
            jump -= 1
        out.append(grid[farthest])
        index = farthest
    return out


def line_clear(xi: XiMesh, start: tuple[float, float, float], end: tuple[float, float, float]) -> bool:
    cells = bresenham(int(start[0]), int(start[2]), int(end[0]), int(end[2]))
    y = start[1]
    for left, right in zip(cells, cells[1:]):
        dist = math.hypot(right[0] - left[0], right[1] - left[1])
        floors = xi.walkable_at(float(right[0]), float(right[1]))
        chosen = None
        for floor in floors:
            if _step_ok(y, floor.y, dist) and _midpoint_ok(xi, float(left[0]), float(left[1]), y, float(right[0]), float(right[1]), floor.y):
                if not xi.ray_blocked(float(left[0]), y, float(left[1]), float(right[0]), floor.y, float(right[1])):
                    chosen = floor
                    break
        if chosen is None:
            return False
        y = chosen.y
    return abs(y - end[1]) <= 0.2


def bresenham(x0: int, z0: int, x1: int, z1: int) -> list[tuple[int, int]]:
    cells = []
    dx, dz = abs(x1 - x0), abs(z1 - z0)
    sx = 1 if x0 < x1 else -1
    sz = 1 if z0 < z1 else -1
    x, z = x0, z0
    if dx >= dz:
        err = dx // 2
        while x != x1:
            cells.append((x, z))
            err -= dz
            if err < 0:
                z += sz
                err += dx
            x += sx
    else:
        err = dz // 2
        while z != z1:
            cells.append((x, z))
            err -= dx
            if err < 0:
                x += sx
                err += dz
            z += sz
    cells.append((x1, z1))
    return cells


def corners_of(grid: list[tuple[float, float, float]]) -> list[tuple[float, float, float]]:
    if len(grid) <= 2:
        return grid
    out = [grid[0]]
    for index in range(1, len(grid) - 1):
        dx1 = grid[index][0] - grid[index - 1][0]
        dz1 = grid[index][2] - grid[index - 1][2]
        dx2 = grid[index + 1][0] - grid[index][0]
        dz2 = grid[index + 1][2] - grid[index][2]
        if dx1 != dx2 or dz1 != dz2:
            out.append(grid[index])
    out.append(grid[-1])
    return out


def print_walk(
    walk: Walk, x1: float, z1: float, x2: float, z2: float, margin: float, y1: float | None = None, y2: float | None = None
) -> None:
    print(f"== cross {label_at(x1, z1, y1)} -> {label_at(x2, z2, y2)} margin {f2(margin)} ==")
    print(
        f"rule: 1-yalm grid, 8 neighbours, |dy| <= {f2(SLOPE_PER_YALM)} per yalm, "
        f"midpoint floor within that slope, ray {f2(RAY_LIFT)} above the floor must miss geometry"
    )
    print(walk.straight)
    if walk.ok:
        print(f"crossing: yes")
        print(f"length: {f2(walk.length)}")
        if walk.worst_at is None:
            print("worst step: 0")
        else:
            left, right, dy, dist = walk.worst_at
            print(
                f"worst step: {f2(walk.worst)} y/yalm dy={f2(dy)} over {f2(dist)} "
                f"at {fmt_pt(*left)} -> {fmt_pt(*right)}"
            )
        print(f"water: {'yes' if walk.water else 'no'}")
        print(f"waypoints: {len(walk.waypoints)}")
        for point in walk.waypoints:
            print(fmt_pt(*point))
        return
    print("crossing: no")
    print(f"reason: {walk.reason}")
    if walk.frontier is not None:
        fx, fy, fz, dist = walk.frontier
        print(f"frontier: {fmt_pt(fx, fy, fz)} {f2(dist)} yalms from B")
    print(f"reachable cells: {walk.reachable}")


def edge_cells(edge: tuple[tuple[float, float, float], tuple[float, float, float]], cell: float) -> set[tuple[int, int]]:
    (x1, _y1, z1), (x2, _y2, z2) = edge
    keys = set()
    length = math.hypot(x2 - x1, z2 - z1)
    steps = max(1, int(length / (cell * 0.5)) + 1)
    for index in range(steps + 1):
        t = index / steps
        keys.add((math.floor((x1 + (x2 - x1) * t) / cell), math.floor((z1 + (z2 - z1) * t) / cell)))
    return keys


def point_on(edge: tuple[tuple[float, float, float], tuple[float, float, float]], t: float) -> tuple[float, float, float]:
    a, b = edge
    return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t)


def closest_pairs(
    edges_a: list,
    edges_b: list,
    count: int,
    separate: float,
) -> list[dict]:
    if not edges_a or not edges_b:
        return []
    if len(edges_a) > len(edges_b):
        swapped = closest_pairs(edges_b, edges_a, count, separate)
        for item in swapped:
            item["a"], item["b"] = item["b"], item["a"]
        return swapped
    cell = 16.0
    buckets: dict[tuple[int, int], list[int]] = defaultdict(list)
    for index, edge in enumerate(edges_b):
        for key in edge_cells(edge, cell):
            buckets[key].append(index)
    chosen: list[dict] = []
    radius = 16.0
    while radius <= 512.0 and len(chosen) < count:
        hits = []
        seen: set[tuple[int, int]] = set()
        reach = int(math.ceil(radius / cell)) + 1
        for ia, edge in enumerate(edges_a):
            near: set[tuple[int, int]] = set()
            for cx, cz in edge_cells(edge, cell):
                for dx in range(-reach, reach + 1):
                    for dz in range(-reach, reach + 1):
                        near.add((cx + dx, cz + dz))
            ax1, az1 = edge[0][0], edge[0][2]
            ax2, az2 = edge[1][0], edge[1][2]
            for key in near:
                for ib in buckets.get(key, ()):
                    if (ia, ib) in seen:
                        continue
                    seen.add((ia, ib))
                    other = edges_b[ib]
                    # Reject pairs whose boxes cannot meet inside this radius.
                    if max(ax1, ax2) + radius < min(other[0][0], other[1][0]):
                        continue
                    if min(ax1, ax2) - radius > max(other[0][0], other[1][0]):
                        continue
                    if max(az1, az2) + radius < min(other[0][2], other[1][2]):
                        continue
                    if min(az1, az2) - radius > max(other[0][2], other[1][2]):
                        continue
                    dist, sa, sb = seg_seg(ax1, az1, ax2, az2, other[0][0], other[0][2], other[1][0], other[1][2])
                    if dist <= radius:
                        hits.append((dist, ia, ib, sa, sb))
        hits.sort()
        chosen = []
        mids: list[tuple[float, float]] = []
        for dist, ia, ib, sa, sb in hits:
            pa = point_on(edges_a[ia], sa)
            pb = point_on(edges_b[ib], sb)
            mid = ((pa[0] + pb[0]) * 0.5, (pa[2] + pb[2]) * 0.5)
            if any(math.hypot(mid[0] - mx, mid[1] - mz) < separate for mx, mz in mids):
                continue
            chosen.append({"gap": dist, "a": pa, "b": pb, "dy": pb[1] - pa[1]})
            mids.append(mid)
            if len(chosen) == count:
                break
        if len(chosen) >= count and (not chosen or chosen[-1]["gap"] + cell < radius):
            break
        radius *= 2.0
    return chosen


def resolve_hit(nav: NavMesh, x: float, z: float, y: float | None = None) -> dict | None:
    if y is not None:
        return nav.floor_near(x, z, y, SNAP_ON)
    hits = [hit for hit in nav.hits_at(x, z) if hit["included"]]
    if hits:
        return hits[0]
    nearest = nav.nearest(x, z, SNAP_ON)
    if nearest is not None and nearest["included"] and nearest["distance"] <= SNAP_ON:
        return nearest
    return None


def print_gaps(
    xi: XiMesh,
    nav: NavMesh,
    x1: float,
    z1: float,
    x2: float,
    z2: float,
    count: int,
    separate: float,
    y1: float | None = None,
    y2: float | None = None,
) -> None:
    print(f"== gaps {label_at(x1, z1, y1)} -> {label_at(x2, z2, y2)} ==")
    print_used_floor(nav, "A", x1, z1, y1, SNAP_ON)
    print_used_floor(nav, "B", x2, z2, y2, SNAP_ON)
    left = resolve_hit(nav, x1, z1, y1)
    right = resolve_hit(nav, x2, z2, y2)
    if left is None or right is None:
        print("no walkable navmesh polygon at one of the points (nothing within 0.5 yalms)")
        return
    lg = nav.stats(left["gid"], "ground")
    rg = nav.stats(right["gid"], "ground")
    lf = nav.stats(left["gid"], "full")
    rf = nav.stats(right["gid"], "full")
    print(
        f"A ground root={lg['root']} polys={lg['count']} pathfinder root={lf['root']} polys={lf['count']} "
        f"merged_by_drops={'yes' if lf['count'] != lg['count'] else 'no'}"
    )
    print(
        f"B ground root={rg['root']} polys={rg['count']} pathfinder root={rf['root']} polys={rf['count']} "
        f"merged_by_drops={'yes' if rf['count'] != rg['count'] else 'no'}"
    )
    same_ground = nav.root(left["gid"], "ground") == nav.root(right["gid"], "ground")
    same_full = nav.root(left["gid"], "full") == nav.root(right["gid"], "full")
    print(f"same ground component: {'yes' if same_ground else 'no'}")
    print(f"same pathfinder component: {'yes' if same_full else 'no'}")
    if same_ground:
        print("no ground-border gap: the two points are on one walkable navmesh island")
        return
    pairs = closest_pairs(nav.borders[lg["root"]], nav.borders[rg["root"]], count, separate)
    if not pairs:
        print("no border pair found within 512 yalms")
        return
    for index, pair in enumerate(pairs, start=1):
        print(
            f"pair {index}: gap {f2(pair['gap'])} yalms dy={f2(pair['dy'])} "
            f"A {fmt_pt(*pair['a'])} B {fmt_pt(*pair['b'])}"
        )
        samples = sample_segment(xi, nav, pair["a"][0], pair["a"][2], pair["b"][0], pair["b"][2], 1.0, pair["a"][1])
        print_summary(samples)


def print_preamble(nav: NavMesh, xi: XiMesh) -> None:
    print("coordinates: game (x, y, z), y grows downward")
    print("navmesh axis flip: file (x, y, z) -> game (x, -y, -z)")
    print("ximesh: already game coordinates")
    box = nav.game_bbox
    print(
        f"navmesh: tiles {len(nav.tiles)} ground {len(nav.ground)} off-mesh links stored "
        f"{sum(len(tile['off']) for tile in nav.tiles)} drops used {len(nav.drops)} "
        f"game bbox x=[{f2(box[0])}, {f2(box[3])}] y=[{f2(box[1])}, {f2(box[4])}] z=[{f2(box[2])}, {f2(box[5])}]"
    )
    print(
        f"ximesh: grid {xi.grid_w}x{xi.grid_h} triangles {len(xi.tris)} "
        f"barrier {xi.barrier_tris} blocks {xi.block_count} placements {xi.place_count}"
    )


def print_floor(xi: XiMesh, nav: NavMesh, x: float, z: float, near: float | None) -> None:
    label = f"== floor {f2(x)} {f2(z)}"
    if near is not None:
        label += f" near {f2(near)}"
    print(label + " ==")
    floors = xi.floors_at(x, z)
    query = server_pick(floors, near) if near is not None else None
    if not floors:
        print("floors: none")
    else:
        print("floors:")
        for floor in floors:
            mark = ""
            if query is not None and abs(floor.y - query.y) <= 0.05 and floor.barrier == query.barrier:
                mark = " query"
            print(f"  y={f2(floor.y)} {floor.name()}{mark}")
    hits = nav.hits_at(x, z)
    if not hits:
        nearest = nav.nearest(x, z, SNAP_REPORT)
        if nearest is None:
            print("navmesh: none within 2.5 yalms")
        else:
            print(
                f"navmesh: none at the point; nearest {f2(nearest['distance'])} yalms "
                f"y={f2(nearest['y'])} {flag_names(nearest['flags'])} area={nearest['area']} "
                f"tile=({nearest['tx']},{nearest['ty']}) poly={nearest['index']}"
            )
        return
    print("navmesh:")
    for hit in hits:
        print(
            f"  y={f2(hit['y'])} {flag_names(hit['flags'])} area={hit['area']} "
            f"tile=({hit['tx']},{hit['ty']}) poly={hit['index']} "
            f"{'walkable' if hit['included'] else 'not-walkable'}"
        )


class Portal:
    __slots__ = ("gid", "ax", "ay", "az", "bx", "by", "bz", "drop")

    def __init__(self, gid: int, a: tuple[float, float, float], b: tuple[float, float, float], drop: bool) -> None:
        self.gid = gid
        self.ax, self.ay, self.az = a
        self.bx, self.by, self.bz = b
        self.drop = drop


class Route:
    __slots__ = ("ok", "why", "length", "straight", "straightness", "poly_count", "polyline", "furthest", "furthest_dist", "side")

    def __init__(self) -> None:
        self.ok = False
        self.why = ""
        self.length = 0.0
        self.straight = 0.0
        self.straightness = 0.0
        self.poly_count = 0
        self.polyline: list[tuple[float, float, float]] = []
        self.furthest: tuple[float, float, float] | None = None
        self.furthest_dist = 0.0
        # Signed yalms off the straight line. Positive is world east (larger x).
        self.side = 0.0


class ViaLeg:
    __slots__ = ("path", "straight", "ratio", "at")

    def __init__(self, path: float, straight: float, at: tuple[float, float, float] | None) -> None:
        self.path = path
        self.straight = straight
        self.ratio = path / straight if straight > 1e-3 else 0.0
        self.at = at


class Vias:
    __slots__ = ("ok", "why", "points", "clearance", "legs", "route")

    def __init__(self) -> None:
        self.ok = False
        self.why = ""
        self.points: list[tuple[float, float, float]] = []
        self.clearance: list[float] = []
        self.legs: list[ViaLeg] = []
        self.route: Route | None = None


def game_of(vert: tuple[float, float, float]) -> tuple[float, float, float]:
    return (vert[0], -vert[1], -vert[2])


def game_center(poly: Poly) -> tuple[float, float, float]:
    sx = sy = sz = 0.0
    for vert in poly.verts:
        gx, gy, gz = game_of(vert)
        sx += gx
        sy += gy
        sz += gz
    n = float(len(poly.verts))
    return (sx / n, sy / n, sz / n)


def dist3(a: tuple[float, float, float], b: tuple[float, float, float]) -> float:
    return math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2])


def dist_xz(ax: float, az: float, bx: float, bz: float) -> float:
    return math.hypot(ax - bx, az - bz)


def seg_dist_xz(px: float, pz: float, ax: float, az: float, bx: float, bz: float) -> float:
    abx, abz = bx - ax, bz - az
    length2 = abx * abx + abz * abz
    if length2 < 1e-12:
        return dist_xz(px, pz, ax, az)
    t = min(1.0, max(0.0, ((px - ax) * abx + (pz - az) * abz) / length2))
    return dist_xz(px, pz, ax + abx * t, az + abz * t)


def lateral_xz(start: tuple[float, float, float], end: tuple[float, float, float], point: tuple[float, float, float]) -> float:
    dx = end[0] - start[0]
    dz = end[2] - start[2]
    span = math.hypot(dx, dz)
    if span < 1e-9:
        return 0.0
    # Positive when `point` is world-east of the straight line (larger x). The cross
    # product has that sign while travel is north and the opposite sign while travel
    # is south, so a southbound leg is flipped.
    signed = ((point[0] - start[0]) * dz - (point[2] - start[2]) * dx) / span
    if dz < 0.0:
        return -signed
    return signed


class BorderGrid:
    """Border edges of one ground island, bucketed so a clearance query stays local."""

    def __init__(self, edges: list[tuple[tuple[float, float, float], tuple[float, float, float]]], cell: float = 8.0) -> None:
        self.cell = cell
        self.buckets: dict[tuple[int, int], list[tuple[tuple[float, float, float], tuple[float, float, float]]]] = defaultdict(list)
        for a, b in edges:
            if dist_xz(a[0], a[2], b[0], b[2]) < 1e-3:
                continue
            ix0 = math.floor(min(a[0], b[0]) / cell)
            ix1 = math.floor(max(a[0], b[0]) / cell)
            iz0 = math.floor(min(a[2], b[2]) / cell)
            iz1 = math.floor(max(a[2], b[2]) / cell)
            for ix in range(ix0, ix1 + 1):
                for iz in range(iz0, iz1 + 1):
                    self.buckets[(ix, iz)].append((a, b))

    def clearance(self, x: float, z: float) -> float:
        cx = math.floor(x / self.cell)
        cz = math.floor(z / self.cell)
        best = math.inf
        # Grow until the nearest edge already found is closer than anything outside the square.
        for radius in range(0, 48):
            for iz in range(cz - radius, cz + radius + 1):
                for ix in range(cx - radius, cx + radius + 1):
                    if radius > 0 and max(abs(ix - cx), abs(iz - cz)) != radius:
                        continue
                    for a, b in self.buckets.get((ix, iz), ()):
                        best = min(best, seg_dist_xz(x, z, a[0], a[2], b[0], b[2]))
            left = (cx - radius) * self.cell
            right = (cx + radius + 1) * self.cell
            bottom = (cz - radius) * self.cell
            top = (cz + radius + 1) * self.cell
            margin = min(x - left, right - x, z - bottom, top - z)
            if best <= margin:
                return best
        return best if math.isfinite(best) else 0.0


def drops_label(use_drops: bool | str) -> str:
    return "no" if not use_drops else "one-way" if use_drops == "one-way" else "two-way"


def build_portals(nav: NavMesh, use_drops: bool | str) -> list[list[Portal]]:
    # Walkable ground polygons. A stored off-mesh drop is an edge down, and also up when the file marks it two-way, as the
    # server walks it. "one-way" keeps only the way down. False leaves the drops out.
    count = len(nav.ground)
    adj: list[list[Portal]] = [[] for _ in range(count)]
    seen: set[tuple[int, int]] = set()

    def join(left: Poly, right: Poly, a: tuple[float, float, float], b: tuple[float, float, float], drop: bool) -> None:
        if left.gid < 0 or right.gid < 0 or left.gid == right.gid:
            return
        key = (left.gid, right.gid) if drop else (min(left.gid, right.gid), max(left.gid, right.gid))
        if key in seen:
            return
        seen.add(key)
        adj[left.gid].append(Portal(right.gid, a, b, drop))
        if not drop:
            adj[right.gid].append(Portal(left.gid, a, b, False))

    for tile in nav.tiles:
        for poly in tile["polys"]:
            if not poly.included:
                continue
            for edge, nei in enumerate(poly.neis):
                if nei == 0 or nei & EXT_LINK:
                    continue
                other_index = nei - 1
                if other_index < 0 or other_index >= len(tile["polys"]):
                    continue
                other = tile["polys"][other_index]
                if not other.included:
                    continue
                va = poly.verts[edge]
                vb = poly.verts[(edge + 1) % len(poly.verts)]
                join(poly, other, game_of(va), game_of(vb), False)
    for tile in nav.tiles:
        neighbours = []
        for direction, (dx, dy) in DIR_DELTA.items():
            neighbours.append((direction, nav.by_coord.get((tile["tx"] + dx, tile["ty"] + dy), ())))
        same = [other for other in nav.by_coord.get((tile["tx"], tile["ty"]), ()) if other is not tile]
        for direction in CARDINAL:
            neighbours.append((direction, same))
        for direction, others in neighbours:
            opposite = (direction + 4) & 7
            for poly, _edge, va, vb in tile["portals"][direction]:
                if not poly.included:
                    continue
                for other_tile in others:
                    for opoly, _oedge, vc, vd in other_tile["portals"][opposite]:
                        if not opoly.included:
                            continue
                        if not portals_touch(va, vb, vc, vd, opposite, other_tile["climb"]):
                            continue
                        join(poly, opoly, game_of(va), game_of(vb), False)
    if use_drops:
        by_gid = {poly.gid: poly for poly in nav.ground}
        for start_gid, end_gid in nav.drops:
            start = by_gid.get(start_gid)
            end = by_gid.get(end_gid)
            if start is None or end is None:
                continue
            join(start, end, game_center(start), game_center(end), True)
            if use_drops != "one-way" and (start_gid, end_gid) in nav.climbs:
                join(end, start, game_center(end), game_center(start), True)
    return adj


def locate_poly(nav: NavMesh, x: float, z: float, y: float | None = None) -> tuple[Poly, float] | None:
    if y is not None:
        near = nav.floor_near(x, z, y, SNAP_REPORT)
        return None if near is None else (near["poly"], float(near["y"]))
    hit = resolve_hit(nav, x, z)
    if hit is None:
        hit = nav.nearest(x, z, 2.5)
        if hit is None or not hit["included"] or hit["distance"] > 2.5:
            return None
    poly = hit["poly"]
    return poly, float(hit["y"])


def _heuristic(centers: list[tuple[float, float, float]], gid: int, goal: int) -> float:
    return dist3(centers[gid], centers[goal])


def astar_polys(
    adj: list[list[Portal]],
    centers: list[tuple[float, float, float]],
    start: int,
    goal: int,
) -> list[tuple[int, Portal | None]] | None:
    if start == goal:
        return [(start, None)]
    open_heap: list[tuple[float, int, int]] = []
    counter = 0
    heapq.heappush(open_heap, (_heuristic(centers, start, goal), counter, start))
    best: dict[int, float] = {start: 0.0}
    parent: dict[int, tuple[int, Portal]] = {}
    closed: set[int] = set()
    found = False
    while open_heap:
        _score, _order, gid = heapq.heappop(open_heap)
        if gid in closed:
            continue
        cost = best[gid]
        if gid == goal:
            found = True
            break
        closed.add(gid)
        for portal in adj[gid]:
            step = dist3(centers[gid], centers[portal.gid])
            nxt = cost + step
            old = best.get(portal.gid)
            if old is not None and nxt >= old - 1e-9:
                continue
            best[portal.gid] = nxt
            parent[portal.gid] = (gid, portal)
            counter += 1
            heapq.heappush(open_heap, (nxt + _heuristic(centers, portal.gid, goal), counter, portal.gid))
    if not found:
        return None
    chain: list[tuple[int, Portal | None]] = [(goal, None)]
    cursor = goal
    while cursor != start:
        prev, portal = parent[cursor]
        chain.append((prev, portal))
        cursor = prev
    chain.reverse()
    return chain


def _orient_portal(
    incoming: tuple[float, float],
    outgoing: tuple[float, float],
    a: tuple[float, float, float],
    b: tuple[float, float, float],
) -> tuple[tuple[float, float, float], tuple[float, float, float]]:
    tx = outgoing[0] - incoming[0]
    tz = outgoing[1] - incoming[1]

    def side(point: tuple[float, float, float]) -> float:
        return tx * (point[2] - incoming[1]) - tz * (point[0] - incoming[0])

    if side(a) >= side(b):
        return a, b
    return b, a


def _area2(a: tuple[float, float], b: tuple[float, float], c: tuple[float, float]) -> float:
    return (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])


def _near2(a: tuple[float, float], b: tuple[float, float]) -> bool:
    return abs(a[0] - b[0]) < 1e-4 and abs(a[1] - b[1]) < 1e-4


def string_pull(
    start: tuple[float, float, float],
    end: tuple[float, float, float],
    portals: list[tuple[tuple[float, float, float], tuple[float, float, float]]],
) -> list[tuple[float, float, float]]:
    # Funnel. Each portal is (left, right) in the direction of travel. The last portal is the end point.
    gates: list[tuple[tuple[float, float, float], tuple[float, float, float]]] = [(start, start)]
    gates.extend(portals)
    gates.append((end, end))
    out: list[tuple[float, float, float]] = [start]
    apex_i = left_i = right_i = 0
    apex = left = right = (start[0], start[2])
    index = 1
    guard = 0
    # Apex only moves forward, so each portal is visited a handful of times.
    limit = len(gates) * 4 + 4
    while index < len(gates) and guard < limit:
        guard += 1
        pleft = (gates[index][0][0], gates[index][0][2])
        pright = (gates[index][1][0], gates[index][1][2])
        # area > 0: the third point is left of the directed first->second edge.
        # A new right vertex tightens when it sits left of the current right wall
        # and still right of the left wall. The left wall is the mirror.
        if _area2(apex, right, pright) >= 0.0:
            if _near2(apex, right) or _area2(apex, left, pright) < 0.0:
                right = pright
                right_i = index
            else:
                out.append(gates[left_i][0])
                apex = left
                apex_i = left_i
                left = right = apex
                left_i = right_i = apex_i
                index = apex_i + 1
                continue
        if _area2(apex, left, pleft) <= 0.0:
            if _near2(apex, left) or _area2(apex, right, pleft) > 0.0:
                left = pleft
                left_i = index
            else:
                out.append(gates[right_i][1])
                apex = right
                apex_i = right_i
                left = right = apex
                left_i = right_i = apex_i
                index = apex_i + 1
                continue
        index += 1
    if guard >= limit:
        return [start, end]
    out.append(end)
    return out


def _point_on_poly(poly: Poly, x: float, z: float) -> tuple[float, float, float] | None:
    height = poly_height(poly, x, -z)
    if height is None:
        return None
    return (x, -height, z)


def interior_point(poly: Poly, borders: BorderGrid, clearance: float) -> tuple[float, float, float] | None:
    center = game_center(poly)
    candidates = [center]
    for vert in poly.verts:
        game = game_of(vert)
        for scale in (0.35, 0.55, 0.75):
            candidates.append(
                (
                    center[0] + (game[0] - center[0]) * scale,
                    center[1] + (game[1] - center[1]) * scale,
                    center[2] + (game[2] - center[2]) * scale,
                )
            )
    best: tuple[float, float, float] | None = None
    best_clear = -1.0
    for cand in candidates:
        on = _point_on_poly(poly, cand[0], cand[2])
        if on is None:
            continue
        gap = borders.clearance(on[0], on[2])
        if gap + 1e-6 >= clearance and gap > best_clear:
            best = on
            best_clear = gap
    return best


def _mesh_height(nav: NavMesh, x: float, z: float, near_y: float | None = None) -> float | None:
    if near_y is not None:
        heights = [float(hit["y"]) for hit in nav.hits_at(x, z) if hit["included"]]
        if heights:
            return min(heights, key=lambda height: abs(height - near_y))
    for hit in nav.hits_at(x, z):
        if hit["included"]:
            return float(hit["y"])
    near = nav.nearest(x, z, 0.3)
    if near is not None and near["included"] and near["distance"] <= 0.3:
        return float(near["y"])
    return None


def _validate_pull(nav: NavMesh, points: list[tuple[float, float, float]]) -> bool:
    # Every sample has to stand on walkable ground. A corner that clips a hole is rejected
    # and the route falls back to polygon centres.
    if len(points) < 2:
        return False
    for left, right in zip(points, points[1:]):
        span = dist_xz(left[0], left[2], right[0], right[2])
        steps = max(1, int(math.ceil(span)))
        for step in range(steps + 1):
            t = step / steps
            x = left[0] + (right[0] - left[0]) * t
            z = left[2] + (right[2] - left[2]) * t
            if _mesh_height(nav, x, z) is None:
                return False
    return True


def _edge_between(chain: list[tuple[int, Portal | None]], gid: int, nxt: int) -> Portal | None:
    for prev_gid, portal in chain:
        if prev_gid == gid and portal is not None and portal.gid == nxt and not portal.drop:
            return portal
    return None


def _polyline_of(
    nav: NavMesh,
    chain: list[tuple[int, Portal | None]],
    centers: list[tuple[float, float, float]],
    start: tuple[float, float, float],
    end: tuple[float, float, float],
    own_floor: bool = False,
) -> list[tuple[float, float, float]]:
    # own_floor: a corner keeps the floor of the polygons it came from. Without it, the topmost floor there.
    # Split on drops so the funnel cannot string a shortcut across the gap a drop jumps.
    runs: list[list[int]] = [[chain[0][0]]]
    for index in range(1, len(chain)):
        gid = chain[index][0]
        portal = chain[index - 1][1]
        if portal is not None and portal.drop:
            runs.append([gid])
        else:
            runs[-1].append(gid)
    pulled: list[tuple[float, float, float]] = []
    for run_index, run in enumerate(runs):
        run_start = start if run_index == 0 else centers[run[0]]
        run_end = end if run_index == len(runs) - 1 else centers[run[-1]]
        portals: list[tuple[tuple[float, float, float], tuple[float, float, float]]] = []
        incoming = (run_start[0], run_start[2])
        pulled_run = False
        for gid, nxt in zip(run, run[1:]):
            edge = _edge_between(chain, gid, nxt)
            if edge is None:
                break
            outgoing = (centers[nxt][0], centers[nxt][2])
            left, right = _orient_portal(incoming, outgoing, (edge.ax, edge.ay, edge.az), (edge.bx, edge.by, edge.bz))
            portals.append((left, right))
            incoming = ((left[0] + right[0]) * 0.5, (left[2] + right[2]) * 0.5)
        else:
            attempt = string_pull(run_start, run_end, portals)
            if _validate_pull(nav, attempt):
                lifted: list[tuple[float, float, float]] = []
                for point in attempt:
                    y = _mesh_height(nav, point[0], point[2], point[1] if own_floor else None)
                    lifted.append((point[0], point[1] if y is None else y, point[2]))
                if pulled and lifted:
                    lifted = lifted[1:]
                pulled.extend(lifted)
                pulled_run = True
        if pulled_run:
            continue
        centers_line = [run_start]
        centers_line.extend(centers[gid] for gid in run)
        centers_line.append(run_end)
        if pulled and centers_line:
            centers_line = centers_line[1:]
        pulled.extend(centers_line)
    if not pulled:
        return [start, end]
    return pulled


def _path_length(points: list[tuple[float, float, float]]) -> float:
    total = 0.0
    for left, right in zip(points, points[1:]):
        total += dist3(left, right)
    return total


def _furthest(start: tuple[float, float, float], end: tuple[float, float, float], points: list[tuple[float, float, float]]) -> tuple[tuple[float, float, float], float, float]:
    best = start
    best_d = 0.0
    best_side = 0.0
    for point in points:
        gap = seg_dist_xz(point[0], point[2], start[0], start[2], end[0], end[2])
        if gap > best_d:
            best = point
            best_d = gap
            best_side = lateral_xz(start, end, point)
    return best, best_d, best_side


def find_route(
    nav: NavMesh, x1: float, z1: float, x2: float, z2: float, use_drops: bool | str, y1: float | None = None, y2: float | None = None
) -> tuple[Route, list[int], list[Poly], list[tuple[float, float, float]]]:
    route = Route()
    empty: tuple[Route, list[int], list[Poly], list[tuple[float, float, float]]] = (route, [], [], [])
    start_hit = locate_poly(nav, x1, z1, y1)
    end_hit = locate_poly(nav, x2, z2, y2)
    if start_hit is None or end_hit is None:
        route.why = "no walkable polygon within 2.5 yalms of the start" if start_hit is None else "no walkable polygon within 2.5 yalms of the end"
        return empty
    start_poly, start_y = start_hit
    end_poly, end_y = end_hit
    polys = list(nav.ground)
    centers = [game_center(poly) for poly in polys]
    # centers is indexed by position in nav.ground, and gid is that index.
    adj = build_portals(nav, use_drops)
    chain = astar_polys(adj, centers, start_poly.gid, end_poly.gid)
    if chain is None:
        route.why = "no path"
        return empty
    start = (x1, start_y, z1)
    end = (x2, end_y, z2)
    corridor = [polys[gid] for gid, _portal in chain]
    gids = [gid for gid, _portal in chain]
    line = _polyline_of(nav, chain, centers, start, end, y1 is not None or y2 is not None)
    route.ok = True
    route.polyline = line
    route.length = _path_length(line)
    route.straight = dist3(start, end)
    route.straightness = route.length / route.straight if route.straight > 1e-3 else 0.0
    route.poly_count = len(gids)
    route.furthest, route.furthest_dist, route.side = _furthest(start, end, line)
    return route, gids, corridor, centers


def _resample(points: list[tuple[float, float, float]], step: float) -> list[tuple[float, float, float, float]]:
    # (x, y, z, distance from the start of the polyline).
    if not points:
        return []
    out = [(points[0][0], points[0][1], points[0][2], 0.0)]
    travelled = 0.0
    for left, right in zip(points, points[1:]):
        span = dist3(left, right)
        if span < 1e-6:
            continue
        marks = max(1, int(math.ceil(span / step)))
        for mark in range(1, marks + 1):
            t = mark / marks
            travelled_at = travelled + span * t
            out.append(
                (
                    left[0] + (right[0] - left[0]) * t,
                    left[1] + (right[1] - left[1]) * t,
                    left[2] + (right[2] - left[2]) * t,
                    travelled_at,
                )
            )
        travelled += span
    return out


def find_vias(
    nav: NavMesh,
    x1: float,
    z1: float,
    x2: float,
    z2: float,
    leg: float,
    use_drops: bool | str,
    clearance: float = 3.0,
    straight_ratio: float = 1.25,
    y1: float | None = None,
    y2: float | None = None,
    any_piece: bool = False,
) -> Vias:
    # any_piece: a via may stand on every ground piece the route uses, not only the largest. For zones joined by drops.
    found = Vias()
    route, gids, corridor, centers = find_route(nav, x1, z1, x2, z2, use_drops, y1, y2)
    found.route = route
    if not route.ok:
        found.why = route.why
        return found
    counts: dict[int, int] = defaultdict(int)
    for poly in nav.ground:
        counts[nav.root(poly.gid, "ground")] += 1
    main = max(counts, key=lambda root: counts[root])
    grids: dict[int, BorderGrid] = {}
    safe: dict[int, tuple[float, float, float]] = {}
    safe_gap: dict[int, float] = {}
    for gid, poly in zip(gids, corridor):
        root = nav.root(gid, "ground")
        if (root != main and not any_piece) or gid in safe:
            continue
        if root not in grids:
            grids[root] = BorderGrid(nav.borders.get(root, []))
        borders = grids[root]
        point = interior_point(poly, borders, clearance)
        if point is None:
            continue
        safe[gid] = point
        safe_gap[gid] = borders.clearance(point[0], point[2])
    samples = _resample(route.polyline, 2.0)
    if len(samples) < 2:
        found.why = "route is a point"
        return found

    def candidate(sample: tuple[float, float, float, float]) -> tuple[tuple[float, float, float], float] | None:
        best: tuple[float, float, float] | None = None
        best_d = 15.0
        best_gap = 0.0
        for gid in gids:
            point = safe.get(gid)
            if point is None:
                continue
            gap = dist_xz(point[0], point[2], sample[0], sample[2])
            if gap < best_d:
                best = point
                best_d = gap
                best_gap = safe_gap[gid]
        if best is None:
            return None
        return best, best_gap

    points: list[tuple[float, float, float]] = []
    gaps: list[float] = []
    legs: list[ViaLeg] = []
    origin = 0
    origin_at = (samples[0][0], samples[0][1], samples[0][2])
    last = len(samples) - 1
    while origin < last:
        best_index = -1
        best_point: tuple[float, float, float] | None = None
        best_gap = 0.0
        end_ok = False
        for index in range(origin + 1, last + 1):
            sample = samples[index]
            path = sample[3] - samples[origin][3]
            if path > leg + 1e-3:
                break
            if index == last:
                straight = dist3(origin_at, (sample[0], sample[1], sample[2]))
                if straight > 1e-3 and path <= straight_ratio * straight + 1e-3:
                    end_ok = True
                break
            picked = candidate(sample)
            if picked is None:
                continue
            point, gap = picked
            straight = dist3(origin_at, point)
            nudge = dist3((sample[0], sample[1], sample[2]), point)
            walked = path + nudge
            # The direct search from one via to the next can run a little longer than this
            # polyline distance once the via sits off the pulled line. Keep 12 yalms in hand.
            budget = leg if leg <= 12.0 else leg - 12.0
            if straight <= 1e-3 or walked > budget + 1e-3 or walked > straight_ratio * straight + 1e-3:
                continue
            best_index = index
            best_point = point
            best_gap = gap
        if end_ok:
            end = (samples[last][0], samples[last][1], samples[last][2])
            walked = samples[last][3] - samples[origin][3]
            legs.append(ViaLeg(walked, dist3(origin_at, end), None))
            break
        if best_point is None or best_index <= origin:
            found.why = "no via keeps the leg inside the length and straightness limits"
            found.points = points
            found.clearance = gaps
            found.legs = legs
            return found
        points.append(best_point)
        gaps.append(best_gap)
        sample = samples[best_index]
        nudge = dist3((sample[0], sample[1], sample[2]), best_point)
        walked = (sample[3] - samples[origin][3]) + nudge
        legs.append(ViaLeg(walked, dist3(origin_at, best_point), best_point))
        origin = best_index
        origin_at = best_point
    else:
        found.why = "via search did not reach the end"
        return found
    found.ok = True
    found.points = points
    found.clearance = gaps
    found.legs = legs
    return found


def print_route(
    nav: NavMesh, x1: float, z1: float, x2: float, z2: float, use_drops: bool | str, y1: float | None = None, y2: float | None = None
) -> Route:
    route, _gids, _corridor, _centers = find_route(nav, x1, z1, x2, z2, use_drops, y1, y2)
    drops = drops_label(use_drops)
    print(f"== route {label_at(x1, z1, y1)} -> {label_at(x2, z2, y2)} drops {drops} ==")
    print_used_floor(nav, "start", x1, z1, y1, SNAP_REPORT)
    print_used_floor(nav, "end", x2, z2, y2, SNAP_REPORT)
    if not route.ok:
        print(f"route: none ({route.why})")
        return route
    side = "east" if route.side >= 0.0 else "west"
    print(
        f"path: length {f2(route.length)} straight {f2(route.straight)} straightness {route.straightness:.3f} "
        f"polys {route.poly_count}"
    )
    assert route.furthest is not None
    print(
        f"furthest from the straight line: {f2(route.furthest_dist)} yalms {side} at {fmt_pt(*route.furthest)}"
    )
    print("polyline: " + " ".join(fmt_pt(*point) for point in route.polyline))
    return route


def print_vias(
    nav: NavMesh,
    x1: float,
    z1: float,
    x2: float,
    z2: float,
    leg: float,
    use_drops: bool | str,
    y1: float | None = None,
    y2: float | None = None,
    ratio: float = 1.25,
    any_piece: bool = False,
) -> Vias:
    found = find_vias(nav, x1, z1, x2, z2, leg, use_drops, straight_ratio=ratio, y1=y1, y2=y2, any_piece=any_piece)
    drops = drops_label(use_drops)
    print(f"== vias {label_at(x1, z1, y1)} -> {label_at(x2, z2, y2)} leg {f2(leg)} drops {drops} ==")
    print_used_floor(nav, "start", x1, z1, y1, SNAP_REPORT)
    print_used_floor(nav, "end", x2, z2, y2, SNAP_REPORT)
    if not found.ok:
        print(f"vias: none ({found.why})")
        return found
    assert found.route is not None
    print(
        f"route: length {f2(found.route.length)} straight {f2(found.route.straight)} "
        f"straightness {found.route.straightness:.3f} polys {found.route.poly_count}"
    )
    print(f"vias: {len(found.points)}")
    for index, (point, gap) in enumerate(zip(found.points, found.clearance), start=1):
        print(f"{index}: {fmt_pt(*point)} clearance {f2(gap)}")
    for index, leg_row in enumerate(found.legs):
        if leg_row.at is None:
            label = f"{len(found.points)} -> end" if found.points else "start -> end"
        elif index == 0:
            label = "start -> 1"
        else:
            label = f"{index} -> {index + 1}"
        print(f"leg {label}: path {f2(leg_row.path)} straight {f2(leg_row.straight)} ratio {leg_row.ratio:.3f}")
    legal = all(row.path <= leg + 1e-2 and (row.straight <= 1e-3 or row.ratio <= ratio + 1e-3) for row in found.legs)
    legal = legal and all(gap + 1e-6 >= 3.0 for gap in found.clearance)
    print(f"legs legal: {'yes' if legal else 'no'}")
    return found


# FAR_VIAS selection. The numbers are the constexprs in bot_far_vias.h; selftest checks they match.
RULE_PASS = 15.0
RULE_CROSS = 60.0
RULE_JOIN = 200.0
RULE_ENTRY = 30.0
RULE_PARTIAL = 2
RULE_SKIP = 2
RULE_SLACK = 2
RULE_HEADER = {
    "kFarViaPass": RULE_PASS,
    "kFarViaCross": RULE_CROSS,
    "kFarViaJoin": RULE_JOIN,
    "kFarViaEntry": RULE_ENTRY,
    "kFarViaPartialRun": float(RULE_PARTIAL),
    "kFarViaSkipRun": float(RULE_SKIP),
    "kFarViaAimSlack": float(RULE_SLACK),
}


def header_text() -> str:
    return (Path(__file__).resolve().parent.parent / "bot_far_vias.h").read_text(encoding="utf-8")


def header_rule_numbers(text: str | None = None) -> dict[str, float]:
    body = header_text() if text is None else text
    found: dict[str, float] = {}
    for name in RULE_HEADER:
        match = re.search(rf"constexpr (?:float|int)\s+{name}\s*=\s*(-?\d+(?:\.\d+)?)f?", body)
        if match is None:
            raise SystemExit(f"mesh-profile: {name} is missing from bot_far_vias.h")
        found[name] = float(match.group(1))
    return found


def header_pair_points(which: str, text: str | None = None) -> list[tuple[float, float, float]]:
    body = header_text() if text is None else text
    match = re.search(rf"{which}\[\] = \{{(.*?)\}};", body, re.S)
    if match is None:
        raise SystemExit(f"mesh-profile: {which} is missing from bot_far_vias.h")
    points = [
        (float(x), float(y), float(z))
        for x, y, z in re.findall(
            r"\{\s*(-?\d+(?:\.\d+)?)f\s*,\s*(-?\d+(?:\.\d+)?)f\s*,\s*(-?\d+(?:\.\d+)?)f\s*\}",
            match.group(1),
        )
    ]
    if len(points) != 2:
        raise SystemExit(f"mesh-profile: {which} has {len(points)} points, expected 2")
    return points


def header_via_points(which: str, text: str | None = None, expected: int = 14) -> list[tuple[float, float, float]]:
    body = header_text() if text is None else text
    match = re.search(rf"{which}\[\] = \{{(.*?)\}};", body, re.S)
    if match is None:
        raise SystemExit(f"mesh-profile: {which} is missing from bot_far_vias.h")
    points = [
        (float(x), float(y), float(z))
        for x, y, z in re.findall(
            r"\{\s*(-?\d+(?:\.\d+)?)f\s*,\s*(-?\d+(?:\.\d+)?)f\s*,\s*(-?\d+(?:\.\d+)?)f\s*\}",
            match.group(1),
        )
    ]
    if len(points) != expected:
        raise SystemExit(f"mesh-profile: {which} has {len(points)} vias, expected {expected}")
    return points


class ViaRow:
    """One kFarViaRows entry of bot_far_vias.h with its tables read."""

    def __init__(self, zone: int, zone_name: str, line: str, direction: str) -> None:
        self.zone = zone
        self.zone_name = zone_name
        self.line = line
        self.direction = direction
        self.vias: list[tuple[float, float, float]] = []
        self.barrier: list[tuple[float, float, float]] = []
        self.goal: tuple[float, float, float] | None = None
        self.entry: tuple[float, float, float] | None = None
        self.beyond: list[tuple[float, float, float]] | None = None
        self.leave: list[tuple[float, float, float]] | None = None


def header_rows(text: str | None = None) -> list[ViaRow]:
    body = header_text() if text is None else text
    match = re.search(r"kFarViaRows\[\] = \{(.*?)\n\};", body, re.S)
    if match is None:
        raise SystemExit("mesh-profile: kFarViaRows is missing from bot_far_vias.h")
    rows: list[ViaRow] = []
    entry = r'\{\s*(\d+),\s*"([^"]+)",\s*"([^"]+)",\s*"([^"]+)",\s*(\w+),\s*(\d+),\s*(\w+),\s*2(?:,\s*(&\w+|nullptr))?(?:,\s*(&\w+|nullptr))?(?:,\s*(\w+))??(?:,\s*(\w+))?\s*\}'
    for zone, zone_name, line, direction, points, count, barrier, goal, start, beyond, leave in re.findall(entry, match.group(1)):
        goal, start = (name.lstrip("&") if name != "nullptr" else "" for name in (goal, start))
        row = ViaRow(int(zone), zone_name, line, direction)
        row.vias = header_via_points(points, body, int(count))
        row.barrier = Barrier(header_pair_points(barrier, body))
        for name in filter(None, (goal, start)):
            found = re.search(rf"{name}\{{\s*(-?[\d.]+)f,\s*(-?[\d.]+)f,\s*(-?[\d.]+)f\s*\}}", body)
            if found is None:
                raise SystemExit(f"mesh-profile: {name} is missing from bot_far_vias.h")
            spot = (float(found.group(1)), float(found.group(2)), float(found.group(3)))
            if name == goal:
                row.goal = spot
            else:
                row.entry = spot
        if beyond:
            row.beyond = row.barrier.beyond = header_pair_points(beyond, body)
        if leave:
            row.leave = header_pair_points(leave, body)
        rows.append(row)
    if len(rows) != match.group(1).count('"') // 6:
        raise SystemExit("mesh-profile: a kFarViaRows entry did not parse")
    return rows


def rows_named(name: str, rows: list[ViaRow]) -> list[ViaRow]:
    """The rows a --simulate-vias NAME means: a zone id, the start of a zone name, or one line tag."""
    want = name.strip().lower().replace("_", " ")
    if not want:
        return []
    return [row for row in rows if want in (str(row.zone), row.line.lower()) or row.zone_name.lower().startswith(want)]


def via_flat(ax: float, az: float, bx: float, bz: float) -> float:
    return math.hypot(ax - bx, az - bz)


def via_seg_dist(px: float, pz: float, ax: float, az: float, bx: float, bz: float) -> float:
    abx, abz = bx - ax, bz - az
    ab2 = abx * abx + abz * abz
    if not ab2 > 0.0:
        return via_flat(px, pz, ax, az)
    t = ((px - ax) * abx + (pz - az) * abz) / ab2
    if t < 0.0:
        t = 0.0
    elif t > 1.0:
        t = 1.0
    return via_flat(px, pz, ax + abx * t, az + abz * t)


def via_crossed(vias: list[tuple[float, float, float]], index: int, x: float, z: float) -> bool:
    if index < 0 or index + 1 >= len(vias):
        return False
    here = vias[index]
    nxt = vias[index + 1]
    bx, bz = x - here[0], z - here[2]
    vx, vz = nxt[0] - here[0], nxt[2] - here[2]
    if bx * vx + bz * vz <= 0.0:
        return False
    return via_seg_dist(x, z, here[0], here[2], nxt[0], nxt[2]) <= RULE_CROSS


def via_within(vias: list[tuple[float, float, float]], index: int, x: float, z: float) -> bool:
    if index < 0 or index >= len(vias):
        return False
    return via_flat(x, z, vias[index][0], vias[index][2]) <= RULE_PASS


def via_nearest(vias: list[tuple[float, float, float]], x: float, z: float) -> tuple[int, float]:
    best_i = 0
    best_d = via_flat(x, z, vias[0][0], vias[0][2])
    for index in range(1, len(vias)):
        dist = via_flat(x, z, vias[index][0], vias[index][2])
        if dist < best_d:
            best_d = dist
            best_i = index
    return best_i, best_d


def via_orient(ax: float, az: float, bx: float, bz: float, cx: float, cz: float) -> float:
    return (bx - ax) * (cz - az) - (bz - az) * (cx - ax)


def via_segments_cross(
    ax: float, az: float, bx: float, bz: float, cx: float, cz: float, dx: float, dz: float
) -> bool:
    o1 = via_orient(ax, az, bx, bz, cx, cz)
    o2 = via_orient(ax, az, bx, bz, dx, dz)
    o3 = via_orient(cx, cz, dx, dz, ax, az)
    o4 = via_orient(cx, cz, dx, dz, bx, bz)
    ab = (o1 > 0.0 and o2 < 0.0) or (o1 < 0.0 and o2 > 0.0)
    cd = (o3 > 0.0 and o4 < 0.0) or (o3 < 0.0 and o4 > 0.0)
    return ab and cd


def via_past_last(vias: list[tuple[float, float, float]], x: float, z: float) -> bool:
    if len(vias) < 2:
        return False
    prev, last = vias[-2], vias[-1]
    bx, bz = x - last[0], z - last[2]
    vx, vz = last[0] - prev[0], last[2] - prev[2]
    return bx * vx + bz * vz > 0.0


def via_blocked(
    barrier: list[tuple[float, float, float]] | None, x: float, z: float, vx: float, vz: float
) -> bool:
    if barrier is None or len(barrier) < 2:
        return False
    return via_segments_cross(x, via_side(barrier, x, z), vx, vz, barrier[0][0], barrier[0][2], barrier[1][0], barrier[1][2])


class Barrier(list):
    """The two barrier points, and the row's box that counts as past them."""

    beyond: list[tuple[float, float, float]] | None = None


def via_side(barrier: list[tuple[float, float, float]], x: float, z: float) -> float:
    """farViaSideZ: a start in the box past the barrier is judged from just past it."""
    beyond = getattr(barrier, "beyond", None)
    if beyond is not None and beyond[0][0] <= x <= beyond[1][0] and beyond[0][2] <= z <= beyond[1][2]:
        return beyond[1][2] + 1.0
    return z


def via_one_side(
    barrier: list[tuple[float, float, float]] | None, goal: tuple[float, float, float] | None, x: float, z: float
) -> bool:
    if goal is None or barrier is None or len(barrier) < 2:
        return False
    west, east = barrier[0], barrier[1]
    bot = via_orient(west[0], west[2], east[0], east[2], x, via_side(barrier, x, z))
    line = via_orient(west[0], west[2], east[0], east[2], goal[0], goal[2])
    return (bot > 0.0 and line > 0.0) or (bot < 0.0 and line < 0.0)


def via_at_entry(entry: tuple[float, float, float] | None, x: float, z: float) -> bool:
    return entry is not None and via_flat(x, z, entry[0], entry[2]) <= RULE_ENTRY


def via_leaves(leave: list[tuple[float, float, float]] | None, x: float, z: float) -> bool:
    return leave is not None and leave[0][0] <= x <= leave[1][0] and leave[0][2] <= z <= leave[1][2]


def via_choose_row(rows: list[ViaRow], x: float, z: float) -> int:
    """farViaChooseRow: the row whose entrance this is, else the one with the nearest via not behind the barrier."""
    best = 0
    best_key = (2, 0.0)
    for index, row in enumerate(rows):
        if via_at_entry(row.entry, x, z):
            return index
        kind, _via, dist = via_join_pick(row.vias, x, z, True, row.barrier)
        key = (1 if kind == "defer" else 0, dist)
        if key < best_key:
            best = index
            best_key = key
    return best


def via_join_pick(
    vias: list[tuple[float, float, float]],
    x: float,
    z: float,
    ignore_limit: bool,
    barrier: list[tuple[float, float, float]] | None = None,
) -> tuple[str, int, float]:
    best = -1
    best_d = 0.0
    for index, point in enumerate(vias):
        dist = via_flat(x, z, point[0], point[2])
        if via_blocked(barrier, x, z, point[0], point[2]):
            continue
        if best < 0 or dist < best_d:
            best = index
            best_d = dist
    if best < 0:
        _index, dist = via_nearest(vias, x, z)
        return "defer", -1, dist
    if not ignore_limit and best_d > RULE_JOIN:
        return "defer", -1, best_d
    if via_crossed(vias, best, x, z):
        best += 1
    if best == len(vias) - 1 and via_past_last(vias, x, z):
        return "line", len(vias), best_d
    return "at", best, best_d


class ViaCursor:
    def __init__(self) -> None:
        self.cursor = -1
        self.skips = 0
        self.aims = 0
        self.seen = 0
        self.joined = False
        self.deferred = False
        self.fallen = False


def via_bump(run: ViaCursor, count: int) -> bool:
    run.aims += 1
    if count > 0 and run.aims > count + RULE_SLACK:
        run.fallen = True
        run.deferred = False
        return True
    return False


def via_would_pass(run: ViaCursor, vias: list[tuple[float, float, float]], x: float, z: float) -> bool:
    index = run.cursor
    if run.fallen or index < 0 or index >= len(vias):
        return False
    if via_within(vias, index, x, z):
        return True
    if index < 32 and (run.seen & (1 << index)) != 0:
        return True
    return via_crossed(vias, index, x, z)


def via_apply_pass(run: ViaCursor, vias: list[tuple[float, float, float]], x: float, z: float) -> bool:
    index = run.cursor
    if run.fallen or index < 0 or index >= len(vias):
        return False
    within = via_within(vias, index, x, z)
    if within and index < 32:
        run.seen |= 1 << index
    latched = index < 32 and (run.seen & (1 << index)) != 0
    crossed = via_crossed(vias, index, x, z)
    if not latched and not crossed:
        return False
    run.cursor = index + 1
    via_bump(run, len(vias))
    return True


def via_advance(
    run: ViaCursor,
    vias: list[tuple[float, float, float]],
    x: float,
    z: float,
    barrier: list[tuple[float, float, float]] | None = None,
    goal: tuple[float, float, float] | None = None,
    late: bool = False,
    entry: tuple[float, float, float] | None = None,
    leave: list[tuple[float, float, float]] | None = None,
) -> None:
    if run.fallen:
        return
    if not run.joined:
        run.joined = True
        if via_leaves(leave, x, z):
            run.fallen = True
            return
        if not late and via_one_side(barrier, goal, x, z):
            run.deferred = True
            return
        kind, index, _dist = via_join_pick(vias, x, z, late or via_at_entry(entry, x, z), barrier)
        if kind == "line":
            run.cursor = len(vias)
            run.deferred = False
            return
        if kind != "at":
            run.deferred = True
            return
        run.cursor = index
        run.deferred = False
        if via_bump(run, len(vias)):
            return
    if run.deferred:
        return
    via_apply_pass(run, vias, x, z)


def via_note_reached(run: ViaCursor) -> None:
    # A good leg breaks the skip streak, the same "in a row" rule as farViaNotePlan.
    run.skips = 0


def via_note_none(run: ViaCursor, index: int, count: int) -> None:
    if run.fallen or index < 0 or index >= count:
        return
    run.skips += 1
    if run.skips >= RULE_SKIP:
        run.fallen = True
        run.deferred = False
        return
    if run.cursor == index:
        run.cursor = index + 1
    via_bump(run, count)


def rule_selftest() -> None:
    numbers = header_rule_numbers()
    for name, value in RULE_HEADER.items():
        if numbers[name] != value:
            raise SystemExit(f"selftest failed: {name} is {numbers[name]} in the header and {value} in the tool")
    north = header_via_points("kFarViaMeriphNorth")
    south = header_via_points("kFarViaMeriphSouth")
    if north[0][2] >= north[-1][2] or south[0][2] <= south[-1][2]:
        raise SystemExit("selftest failed: via tables do not run north and south")
    bend = [(0.0, 0.0, 0.0), (100.0, 0.0, 0.0), (100.0, 0.0, 100.0)]
    if not via_crossed(bend, 0, 40.0, -5.0) or via_crossed(bend, 1, 40.0, -5.0):
        raise SystemExit("selftest failed: bend cross test")
    if via_crossed(bend, 0, 110.0, 80.0):
        raise SystemExit("selftest failed: a point far from the segment counted as crossed")
    toy = [(0.0, 0.0, 0.0), (0.0, 0.0, 100.0), (0.0, 0.0, 200.0)]
    kind, _index, dist = via_join_pick(toy, 300.0, 0.0, False)
    if kind != "defer" or not dist > RULE_JOIN:
        raise SystemExit("selftest failed: 200 yalm join")
    kind, index, _dist = via_join_pick(toy, 0.0, 250.0, True)
    if kind != "line" or index != len(toy):
        raise SystemExit(f"selftest failed: past the last via joined {kind} {index}")
    gap = [(-180.0, 0.0, 0.0), (0.0, 0.0, 120.0)]
    bar = [(-40.0, 0.0, 50.0), (40.0, 0.0, 50.0)]
    kind, index, _dist = via_join_pick(gap, 0.0, 30.0, True, bar)
    if kind != "at" or index != 0:
        raise SystemExit(f"selftest failed: barrier join {kind} {index}")
    streak = ViaCursor()
    streak.joined = True
    streak.cursor = 0
    via_note_none(streak, 0, 3)
    via_note_reached(streak)
    via_note_none(streak, 1, 3)
    if streak.skips != 1 or streak.fallen:
        raise SystemExit("selftest failed: a good leg did not reset skips")
    barrier = header_pair_points("kFarViaMeriphBarrier")
    if barrier[0][0] >= -400.0 or barrier[1][0] != -20.0 or barrier[0][2] != 218.0:
        raise SystemExit(f"selftest failed: barrier {barrier}")
    kind, index, _dist = via_join_pick(north, -276.9, 171.0, True, barrier)
    if kind != "at" or index != 5:
        raise SystemExit(f"selftest failed: ledge join {kind} {index}")
    kind, index, _dist = via_join_pick(north, -438.8, 190.4, True, barrier)
    if kind != "at" or index != 11:
        raise SystemExit(f"selftest failed: west rim join {kind} {index}")
    kind, index, _dist = via_join_pick(south, -280.25, 168.75, False, barrier)
    if kind != "at" or index != 7:
        raise SystemExit(f"selftest failed: south ledge join {kind} {index}")
    kind, index, _dist = via_join_pick(north, -454.6, 661.8, False, barrier)
    if kind != "line":
        raise SystemExit(f"selftest failed: past last north via {kind} {index}")
    table = header_rows()
    rows = {row.line: row for row in table}
    if [row.line for row in table] != ["z3b2", "z3b0", "z326", "z324", "z320", "z2w2", "z2w2", "z2w2", "z2w8", "z2w0", "z020"]:
        raise SystemExit(f"selftest failed: rows {[row.line for row in table]}")
    if rows["z3b2"].vias != north or rows["z3b0"].vias != south or rows["z3b2"].barrier != barrier or rows["z3b2"].goal is not None:
        raise SystemExit("selftest failed: the Meriphataud rows changed")
    for name, lines in (("Meriphataud", 2), ("119", 2), ("rolanberry_fields", 3), ("110", 3), ("z326", 1), ("", 0), ("Jugner", 5), ("z2w2", 3), ("Carpenters", 1), ("Batallia", 0)):
        if len(rows_named(name, table)) != lines:
            raise SystemExit(f"selftest failed: --simulate-vias {name!r} did not name {lines} rows")
    for line, x, z, late, want in (
        ("z326", -124.2, -915.0, False, ("at", 0)),
        ("z324", -124.2, -915.0, False, ("at", 0)),
        ("z320", 332.6, 608.0, False, ("at", 0)),
        ("z326", 64.0, -1.4, True, ("at", 6)),
        ("z324", 64.0, -1.4, True, ("at", 6)),
        ("z320", 64.0, -1.4, True, ("at", 8)),
    ):
        row = rows[line]
        got = via_join_pick(row.vias, x, z, late, row.barrier)[:2]
        if got != want or via_one_side(row.barrier, row.goal, x, z) != (line == "z320" and x == 64.0):
            raise SystemExit(f"selftest failed: {line} join from {x} {z} is {got}")
    batallia = ViaCursor()
    via_advance(batallia, rows["z320"].vias, -39.2, 635.3, rows["z320"].barrier, rows["z320"].goal, entry=rows["z320"].entry)
    if batallia.deferred or batallia.cursor != 1 or rows["z326"].entry is not None or rows["z324"].entry is not None:
        raise SystemExit("selftest failed: the Batallia entrance join")
    to_batallia = rows_named("z2w2", table)
    for x, z, road, via in ((341.844, 15.117, 0, 0), (-583.857, -441.11, 1, 0), (-239.556, -591.281, 2, 0), (477.4, 319.6, 0, 1)):
        number = via_choose_row(to_batallia, x, z)
        row = to_batallia[number]
        run = ViaCursor()
        via_advance(run, row.vias, x, z, row.barrier, row.goal, entry=row.entry, leave=row.leave)
        if number != road or run.cursor != via or run.deferred or run.fallen:
            raise SystemExit(f"selftest failed: Jugner {x} {z} took road {number + 1} via {run.cursor + 1}")
    for row in table:
        if row.beyond is None:
            continue
        inside = (420.0, 350.0)
        north = via_join_pick(row.vias, *inside, True, row.barrier)
        if row.vias[min(north[1], len(row.vias) - 1)][2] <= row.barrier[0][2] or via_one_side(row.barrier, row.goal, *inside) != (row.line == "z2w2"):
            raise SystemExit(f"selftest failed: the Jugner valley joins {row.line} at {north}")
    tomb = ViaCursor()
    via_advance(tomb, to_batallia[0].vias, -339.471, 462.074, to_batallia[0].barrier, to_batallia[0].goal, leave=to_batallia[0].leave)
    if not tomb.fallen or any(row.leave is None for row in table[5:10]) or any(row.leave for row in table[:5] + table[10:]):
        raise SystemExit("selftest failed: the King Ranperre's Tomb landing is steered")
    if not via_one_side(rows["z324"].barrier, rows["z324"].goal, 332.6, 608.0):
        raise SystemExit("selftest failed: Lower Jeuno to Sauromugue is not a one-side trip")
    one_way = [[Portal(1, (0.0, 0.0, 0.0), (1.0, 0.0, 0.0), True)], []]
    to_low, _parent = graph_dijkstra(reverse_portals(one_way), [(0.0, 0.0, 0.0), (3.0, 0.0, 0.0)], 1)
    to_high, _parent = graph_dijkstra(reverse_portals(one_way), [(0.0, 0.0, 0.0), (3.0, 0.0, 0.0)], 0)
    if to_low[0] != 3.0 or math.isfinite(to_high[1]):
        raise SystemExit("selftest failed: a drop was walked upward")
    run = ViaCursor()
    via_advance(run, toy, 0.0, -40.0)
    via_advance(run, toy, 0.0, 50.0)
    held = run.cursor
    via_advance(run, toy, 0.0, -40.0)
    if run.cursor < held:
        raise SystemExit("selftest failed: cursor moved backward")


class ViaWalk:
    def __init__(self) -> None:
        self.arrived = False
        self.backward = False
        self.repeat = False
        self.excess = 0.0
        self.first = 0.0
        self.steered = 0.0
        self.direct = 0.0
        self.deferred = False
        self.left = False
        self.row = 0
        self.join = -1
        self.nearest = 0.0
        self.aims: list[int] = []


def graph_dijkstra(
    adj: list[list[Portal]],
    centers: list[tuple[float, float, float]],
    source: int,
) -> tuple[list[float], list[int]]:
    dist = [math.inf] * len(centers)
    parent = [-1] * len(centers)
    dist[source] = 0.0
    heap: list[tuple[float, int]] = [(0.0, source)]
    while heap:
        cost, gid = heapq.heappop(heap)
        if cost > dist[gid] + 1e-9:
            continue
        here = centers[gid]
        for portal in adj[gid]:
            step = dist3(here, centers[portal.gid])
            nxt = cost + step
            if nxt < dist[portal.gid]:
                dist[portal.gid] = nxt
                parent[portal.gid] = gid
                heapq.heappush(heap, (nxt, portal.gid))
    return dist, parent


def walk_vias(
    start: int,
    centers: list[tuple[float, float, float]],
    vias: list[tuple[float, float, float]],
    via_gids: list[int | None],
    via_dist: list[list[float]],
    via_parent: list[list[int]],
    line_dist: list[float],
    line_gid: int,
    barrier: list[tuple[float, float, float]] | None = None,
    goal: tuple[float, float, float] | None = None,
    late: bool = False,
    entry: tuple[float, float, float] | None = None,
    leave: list[tuple[float, float, float]] | None = None,
) -> ViaWalk:
    out = ViaWalk()
    count = len(vias)
    sx, _sy, sz = centers[start]
    kind, join_index, nearest = via_join_pick(vias, sx, sz, late or via_at_entry(entry, sx, sz), barrier)
    out.nearest = nearest
    out.join = -2 if kind == "line" else join_index
    run = ViaCursor()
    via_advance(run, vias, sx, sz, barrier, goal, late, entry, leave)
    out.left = via_leaves(leave, sx, sz)
    for _ in range(count + 2):
        if run.fallen or run.deferred or run.cursor < 0 or run.cursor >= count:
            break
        before = run.cursor
        via_apply_pass(run, vias, sx, sz)
        if run.cursor == before:
            break
    out.deferred = run.deferred
    length = 0.0
    first: float | None = None
    pos = start
    arrived = False

    def take_line(gid: int) -> None:
        nonlocal length, first, arrived
        span = line_dist[gid]
        if not math.isfinite(span):
            return
        length += span
        if first is None:
            first = span
        arrived = True

    if run.fallen or run.deferred or run.cursor < 0 or (run.cursor >= count and run.joined):
        take_line(start if run.cursor < 0 or run.deferred or run.fallen else pos)
    else:
        for _ in range(count + 4):
            if run.fallen or run.cursor >= count:
                take_line(pos)
                break
            cx, _cy, cz = centers[pos]
            if via_would_pass(run, vias, cx, cz):
                via_apply_pass(run, vias, cx, cz)
                via_note_reached(run)
                continue
            aim = run.cursor
            out.aims.append(aim)
            target = via_gids[aim]
            reachable = target is not None and math.isfinite(via_dist[aim][pos])
            if not reachable or target is None:
                if first is None:
                    first = 0.0
                via_note_none(run, aim, count)
                continue
            walked = 0.0
            gid = pos
            prev = -1
            landed = False
            seen = 0
            while seen <= len(centers):
                if prev >= 0:
                    walked += dist3(centers[prev], centers[gid])
                samples = [(centers[gid][0], centers[gid][2])]
                if gid == target:
                    samples.append((vias[aim][0], vias[aim][2]))
                hit = False
                hx = hz = 0.0
                for sample_x, sample_z in samples:
                    if via_would_pass(run, vias, sample_x, sample_z):
                        hit = True
                        hx, hz = sample_x, sample_z
                        break
                if hit:
                    length += walked
                    if first is None:
                        first = walked
                    pos = gid
                    via_apply_pass(run, vias, hx, hz)
                    via_note_reached(run)
                    landed = True
                    break
                if gid == target:
                    break
                nxt = via_parent[aim][gid]
                if nxt < 0:
                    break
                prev = gid
                gid = nxt
                seen += 1
            if landed:
                continue
            length += walked
            if first is None:
                first = walked
            pos = gid
            via_note_none(run, aim, count)
        else:
            take_line(pos)
    if line_gid == start and not arrived:
        arrived = True
        if first is None:
            first = 0.0
    out.arrived = arrived
    out.steered = length
    out.direct = line_dist[start]
    if math.isfinite(out.direct):
        out.excess = length - out.direct
    else:
        out.excess = math.inf
        out.arrived = False
    for index in range(1, len(out.aims)):
        if out.aims[index] < out.aims[index - 1]:
            out.backward = True
        if out.aims[index] == out.aims[index - 1]:
            out.repeat = True
    if first is None:
        first = 0.0
    out.first = first
    return out


def main_island(nav: NavMesh) -> tuple[int, list[int]]:
    counts: dict[int, int] = defaultdict(int)
    for poly in nav.ground:
        counts[nav.root(poly.gid, "ground")] += 1
    root = max(counts, key=lambda item: counts[item])
    gids = [poly.gid for poly in nav.ground if nav.root(poly.gid, "ground") == root]
    return root, gids


def reverse_portals(adj: list[list[Portal]]) -> list[list[Portal]]:
    """Every edge turned round, so a search from a target finds the way to it."""
    out: list[list[Portal]] = [[] for _ in adj]
    for gid, edges in enumerate(adj):
        for edge in edges:
            out[edge.gid].append(Portal(gid, (edge.ax, edge.ay, edge.az), (edge.bx, edge.by, edge.bz), edge.drop))
    return out


# Per zone: where each line is entered (x, z and, where floors overlap, the height), and points to report by name
# (label, x, z, directions and maybe a height).
SIM_LINES = {
    2: {"jugner": (0.786, -819.851, -10.312)},
    119: {"north": (-454.6, 661.8), "south": (-121.9, -616.3)},
    104: {"batallia": (591.9, 560.1, -7.6), "carpenters": (344.389, 8.197, -6.769), "latheine": (-599.998, -440.077, -16.683)},
    110: {"jeuno": (340.1, 613.4), "sauromugue": (376.9, 480.0), "pashhow": (-124.2, -920.1)},
}
SIM_NAMED = {
    2: (
        ("San d'Oria entry", -479.621, 665.350, ("jugner",), -8.141),
        ("Jugner entry z2wa", -419.796, -554.553, ("jugner",), -8.943),
        ("Survival Guide", 225.0, -528.0, ("jugner",), -2.0),
        ("ledge over the line", -57.0, -720.0, ("jugner",), 12.6),
        ("(270, -650)", 270.3, -649.8, ("jugner",), 5.9),
    ),
    119: (
        ("canyon ledge", -277.0, 171.0, ("north", "south")),
        ("west rim", -438.8, 190.4, ("north", "south")),
        ("(607, -450)", 607.0, -450.0, ("north",)),
        ("(403, -100)", 403.0, -100.0, ("south",)),
        ("(100.4, -230.0)", 100.4, -230.0, ("south",)),
        ("Tahrongi entry", -121.9, -616.3, ("north", "south")),
        ("Sauromugue line", -454.6, 661.8, ("north", "south")),
        ("Survival Guide", -297.0, 418.0, ("north", "south")),
    ),
    110: (
        ("south pocket", 64.0, -1.4, ("jeuno", "sauromugue", "pashhow")),
        ("south pocket 2", 79.5, -1.9, ("jeuno", "sauromugue", "pashhow")),
        ("east pocket", 162.8, 10.1, ("jeuno", "sauromugue", "pashhow")),
        ("low ground", 193.6, 25.9, ("jeuno", "sauromugue", "pashhow")),
        ("Lower Jeuno entry", 332.6, 608.0, ("sauromugue", "pashhow")),
        ("Sauromugue line", 376.9, 480.0, ("jeuno", "pashhow")),
        ("Pashhow entry", -124.2, -915.0, ("jeuno", "sauromugue")),
        ("Batallia entry", -39.2, 635.3, ("pashhow",)),
        ("Crawlers' Nest entry", -381.7, -788.1, ("jeuno", "sauromugue"), -31.068),
        ("Crawlers' Nest west entry", -788.7, -502.1, ("jeuno", "sauromugue"), -39.278),
    ),
    104: (
        ("Carpenters' entry", 341.844, 15.117, ("batallia", "latheine"), -5.005),
        ("La Theine entry", -583.857, -441.110, ("batallia", "carpenters"), -9.344),
        ("Davoi entry", -239.556, -591.281, ("batallia",), -10.381),
        ("Batallia entry", 584.034, 558.296, ("carpenters", "latheine"), -8.476),
        ("King Ranperre's entry", -339.471, 462.074, ("batallia", "carpenters", "latheine"), -6.782),
        ("valley (420, 350)", 420.0, 350.0, ("batallia", "carpenters", "latheine"), 0.0),
        ("valley (460, 350)", 460.0, 350.0, ("batallia", "carpenters", "latheine"), -3.4),
        ("valley (560, 350)", 560.0, 350.0, ("batallia", "carpenters", "latheine"), 0.0),
        ("raised ground", 477.4, 319.6, ("batallia", "carpenters", "latheine"), -38.6),
    ),
}
SIM_DETOUR = 1.5  # a joined start whose steered way is longer than this many times its direct route is reported
SIM_CELL = 40.0
# These zones are searched with stored drops, as the server walks them, and print the late join of a named point that defers.
SIM_DROPS = {2, 104, 110}
# These zones have overlapping floors on the road, so their vias are located by height too.
SIM_HEIGHTS = {2, 104}


def print_detours(direction: str, walks: list[tuple[tuple[float, float, float], ViaWalk, str]]) -> None:
    """Joined starts that the vias send much further than the direct route, grouped by where they are."""
    joined = [item for item in walks if item[1].aims and item[1].arrived and math.isfinite(item[1].direct) and item[1].direct > 0.0]
    cells: dict[tuple[int, int], list] = defaultdict(list)
    for at, walked, join in joined:
        if walked.steered > SIM_DETOUR * walked.direct:
            cells[(math.floor(at[0] / SIM_CELL), math.floor(at[2] / SIM_CELL))].append((walked.steered / walked.direct, at, walked, join))
    total = sum(len(found) for found in cells.values())
    print(f"{direction}: over{SIM_DETOUR:g}x {total} of {len(joined)} joined starts, in {len(cells)} cells of {SIM_CELL:.0f} yalms")
    for found in sorted(cells.values(), key=lambda found: -max(item[2].excess for item in found)):
        ratio, at, walked, join = max(found, key=lambda item: item[2].excess)
        xs = [item[1][0] for item in found]
        zs = [item[1][2] for item in found]
        print(
            f"  detour {direction} x {f2(min(xs))}..{f2(max(xs))} z {f2(min(zs))}..{f2(max(zs))}: starts {len(found)} worst at "
            f"{fmt_pt(*at)} {ratio:.2f}x steered {f2(walked.steered)} direct {f2(walked.direct)} join {join}"
        )


def simulate_vias(nav: NavMesh, name: str = "Meriphataud") -> int:
    rule_selftest()
    rows = rows_named(name, header_rows())
    if not rows or len({row.zone for row in rows}) != 1:
        known = ", ".join(f"{row.zone_name} {row.line}" for row in header_rows())
        print(f"mesh-profile: --simulate-vias {name}: no single zone matches (rows: {known})", file=sys.stderr)
        return 2
    zone = rows[0].zone
    if zone not in SIM_LINES or any(row.direction not in SIM_LINES[zone] for row in rows):
        print(f"mesh-profile: --simulate-vias {name}: no line points for zone {zone}", file=sys.stderr)
        return 2
    drops = zone in SIM_DROPS
    groups: dict[str, list[ViaRow]] = {}
    for row in rows:
        groups.setdefault(row.direction, []).append(row)
    _root, starts = main_island(nav)
    centers = [game_center(poly) for poly in nav.ground]
    print(f"building the ground graph ({len(nav.ground)} polygons, {len(starts)} on the main island)", file=sys.stderr)
    adj = reverse_portals(build_portals(nav, True)) if drops else build_portals(nav, False)
    named = SIM_NAMED.get(zone, ())
    print(
        f"== simulate-vias ==\n"
        f"rule pass {RULE_PASS:.0f} cross {RULE_CROSS:.0f} join {RULE_JOIN:.0f} "
        f"partials {RULE_PARTIAL} skips {RULE_SKIP} aim-slack {RULE_SLACK}"
    )
    reports: dict[str, dict[int, ViaWalk]] = {}
    prepared: dict[str, tuple] = {}

    def walk_from(direction: str, gid: int, late: bool = False) -> ViaWalk:
        roads, line_dist, line_gid = prepared[direction]
        number = via_choose_row(groups[direction], centers[gid][0], centers[gid][2]) if len(roads) > 1 else 0
        row, via_gids, via_dist, via_parent = roads[number]
        walked = walk_vias(
            gid, centers, row.vias, via_gids, via_dist, via_parent, line_dist, line_gid, row.barrier, row.goal, late, row.entry, row.leave
        )
        walked.row = number
        return walked

    def join_text(direction: str, walked: ViaWalk) -> str:
        row = groups[direction][walked.row]
        if walked.left:
            return "left alone"
        if walked.deferred:
            return "deferred"
        if walked.join == -2:
            return "line"
        if walked.join < 0:
            return "none"
        road = f" road {walked.row + 1}" if len(groups[direction]) > 1 else ""
        return f"{walked.join + 1}/{len(row.vias)}{road}"

    for direction, group in groups.items():
        print(f"searching {direction}", file=sys.stderr)
        line_hit = locate_poly(nav, *SIM_LINES[zone][direction])
        if line_hit is None:
            print(f"{direction}: zone line has no polygon")
            return 2
        line_gid = line_hit[0].gid
        line_dist, _line_parent = graph_dijkstra(adj, centers, line_gid)
        roads = []
        for number, row in enumerate(group, start=1):
            via_gids: list[int | None] = []
            via_dist: list[list[float]] = []
            via_parent: list[list[int]] = []
            for index, point in enumerate(row.vias, start=1):
                hit = locate_poly(nav, point[0], point[2], point[1] if zone in SIM_HEIGHTS else None)
                if hit is None:
                    road = f" road {number}" if len(group) > 1 else ""
                    print(f"{direction}{road} via {index} is off the mesh")
                    via_gids.append(None)
                    via_dist.append([math.inf] * len(centers))
                    via_parent.append([-1] * len(centers))
                    continue
                dist, parent = graph_dijkstra(adj, centers, hit[0].gid)
                via_gids.append(hit[0].gid)
                via_dist.append(dist)
                via_parent.append(parent)
            roads.append((row, via_gids, via_dist, via_parent))
        prepared[direction] = (roads, line_dist, line_gid)
        never = backward = repeat = longer = 0
        longest = -1.0
        longest_at = (0.0, 0.0)
        longest_joined = -1.0
        longest_joined_at = (0.0, 0.0)
        by_gid: dict[int, ViaWalk] = {}
        for done, gid in enumerate(starts, start=1):
            if done % 4000 == 0:
                print(f"{direction}: {done}/{len(starts)}", file=sys.stderr)
            walked = walk_from(direction, gid)
            by_gid[gid] = walked
            if not walked.arrived:
                never += 1
            if walked.backward:
                backward += 1
            if walked.repeat:
                repeat += 1
            if math.isfinite(walked.excess) and walked.excess >= 300.0:
                longer += 1
            if walked.first > longest:
                longest = walked.first
                longest_at = (centers[gid][0], centers[gid][2])
            if not walked.deferred and walked.first > longest_joined:
                longest_joined = walked.first
                longest_joined_at = (centers[gid][0], centers[gid][2])
        reports[direction] = by_gid
        share = 100.0 * longer / len(starts) if starts else 0.0
        print(
            f"{direction}: starts {len(starts)} never {never} backward {backward} repeat {repeat} "
            f"longer300 {longer} ({share:.2f}%) longest-first {f2(longest)} at {f2(longest_at[0])} {f2(longest_at[1])} "
            f"longest-joined {f2(longest_joined)} at {f2(longest_joined_at[0])} {f2(longest_joined_at[1])}"
        )
        print_detours(direction, [(centers[gid], walked, join_text(direction, walked)) for gid, walked in by_gid.items()])
    for label, x, z, which, *height in named:
        hit = locate_poly(nav, x, z, *height)
        if hit is None:
            print(f"named {label}: no polygon at {f2(x)} {f2(z)}")
            continue
        gid = hit[0].gid
        component = nav.stats(gid, "ground")["count"]
        for direction in groups:
            if direction not in which:
                continue
            walked = reports[direction].get(gid)
            if walked is None:
                walked = walk_from(direction, gid)
            main = gid in reports[direction]
            join = join_text(direction, walked)
            aims = ",".join(str(index + 1) for index in walked.aims) if walked.aims else "-"
            island = "main" if main else "other"
            print(
                f"named {label} {direction}: component {component} {island} join {join} nearest {f2(walked.nearest)} "
                f"arrived {'yes' if walked.arrived else 'no'} backward {'yes' if walked.backward else 'no'} "
                f"repeat {'yes' if walked.repeat else 'no'} steered {f2(walked.steered)} "
                f"direct {f2(walked.direct)} excess {f2(walked.excess)} first {f2(walked.first)} aims {aims}"
            )
            if drops and walked.deferred:
                rejoin = walk_from(direction, gid, late=True)
                late_join = join_text(direction, rejoin)
                late_aims = ",".join(str(index + 1) for index in rejoin.aims) if rejoin.aims else "-"
                print(
                    f"named {label} {direction} late-join: {late_join} nearest {f2(rejoin.nearest)} "
                    f"arrived {'yes' if rejoin.arrived else 'no'} steered {f2(rejoin.steered)} "
                    f"first {f2(rejoin.first)} aims {late_aims}"
                )
            if main:
                continue
            best = -1
            best_d = math.inf
            for other in starts:
                gap = via_flat(centers[other][0], centers[other][2], x, z)
                if gap < best_d:
                    best_d = gap
                    best = other
            if best < 0:
                continue
            near = reports[direction][best]
            near_join = join_text(direction, near)
            near_aims = ",".join(str(index + 1) for index in near.aims) if near.aims else "-"
            print(
                f"named {label} {direction} nearest-main: {f2(best_d)} yalms at "
                f"{f2(centers[best][0])} {f2(centers[best][2])} join {near_join} nearest {f2(near.nearest)} "
                f"arrived {'yes' if near.arrived else 'no'} excess {f2(near.excess)} first {f2(near.first)} aims {near_aims}"
            )
    return 0


class NumParser(argparse.ArgumentParser):
    def _parse_optional(self, arg_string):  # type: ignore[override]
        # Game coordinates are negative. Do not treat -277 as a flag.
        if arg_string and arg_string[0] == "-" and len(arg_string) > 1 and (arg_string[1].isdigit() or arg_string[1] == "."):
            return None
        return super()._parse_optional(arg_string)


class SpotAction(argparse.Action):
    """Appends [(x, z, y or None), ...]. A point is two numbers X Z, or one word X,Y,Z."""

    def __init__(self, *args, count: int = 1, **kwargs) -> None:
        self.count = count
        super().__init__(*args, nargs="+", **kwargs)

    def __call__(self, parser, namespace, values, option_string=None) -> None:
        usage = "one point" if self.count == 1 else f"{self.count} points"
        spots: list[tuple[float, float, float | None]] = []
        words = list(values)
        try:
            while words:
                word = words.pop(0)
                if "," in word:
                    x, y, z = (float(part) for part in word.split(","))
                    spots.append((x, z, y))
                else:
                    spots.append((float(word), float(words.pop(0)), None))
        except (ValueError, IndexError):
            parser.error(f"{option_string} takes {usage}, each X Z or X,Y,Z")
        if len(spots) != self.count:
            parser.error(f"{option_string} takes {usage}, each X Z or X,Y,Z")
        rows = list(getattr(namespace, self.dest) or [])
        rows.append(spots)
        setattr(namespace, self.dest, rows)


def build_parser() -> NumParser:
    parser = NumParser(prog="mesh-profile", description="Profile a zone navmesh and its collision mesh in game coordinates.")
    parser.add_argument("--selftest", action="store_true", help="run the built-in synthetic mesh checks")
    parser.add_argument("--nav", help="path to a .nav file")
    parser.add_argument("--xi", help="path to a .ximesh file")
    parser.add_argument("--floor", action=SpotAction, metavar="POINT", help="X Z, or X,Y,Z for the floor nearest height Y")
    parser.add_argument("--profile", action=SpotAction, count=2, metavar="POINT", help="two points, each X Z or X,Y,Z")
    parser.add_argument("--island", action=SpotAction, metavar="POINT", help="X Z, or X,Y,Z for the floor nearest height Y")
    parser.add_argument("--cross", action=SpotAction, count=2, metavar="POINT", help="two points, each X Z or X,Y,Z")
    parser.add_argument("--gaps", action=SpotAction, count=2, metavar="POINT", help="two points, each X Z or X,Y,Z")
    parser.add_argument("--route", action=SpotAction, count=2, metavar="POINT", help="two points, each X Z or X,Y,Z")
    parser.add_argument("--vias", action=SpotAction, count=2, metavar="POINT", help="two points, each X Z or X,Y,Z")
    parser.add_argument(
        "--simulate-vias",
        nargs="?",
        const="Meriphataud",
        metavar="ZONE",
        help="run the FAR_VIAS cursor on every main-island polygon for the rows of ZONE: a zone id, the start of a "
        "zone name, or one line tag such as z326 (default Meriphataud)",
    )
    parser.add_argument(
        "--drops",
        choices=("two-way", "one-way", "none"),
        default="two-way",
        help="stored off-mesh drops in --route and --vias: two-way as the server walks them (default), one-way down only, or none",
    )
    parser.add_argument("--no-drops", action="store_true", help="the same as --drops none")
    parser.add_argument("--leg", type=float, default=150.0, help="longest via leg, in yalms of path (default 150)")
    parser.add_argument("--ratio", type=float, default=1.25, help="longest via leg against its straight line (default 1.25)")
    parser.add_argument("--any-piece", action="store_true", help="--vias may use every ground piece on the route, not only the largest")
    parser.add_argument("--step", type=float, default=1.0)
    parser.add_argument("--near", type=float)
    parser.add_argument("--margin", type=float, default=64.0)
    parser.add_argument("--n", type=int, default=5)
    parser.add_argument("--separate", type=float, default=20.0)
    parser.add_argument("--limit", type=int, default=300000)
    return parser


def _finite(spots: list[tuple[float, float, float | None]]) -> None:
    if not all(value is None or math.isfinite(value) for spot in spots for value in spot):
        raise SystemExit("mesh-profile: coordinates must be finite")


def main(argv: list[str] | None = None) -> int:
    if argv is None:
        argv = sys.argv[1:]
    if "--selftest" in argv:
        return selftest()
    parser = build_parser()
    args = parser.parse_args(argv)
    mesh_actions = ("floor", "profile", "island", "cross", "gaps", "route", "vias")
    actions = any(getattr(args, name) for name in mesh_actions) or args.simulate_vias is not None
    if not actions:
        parser.error("give --floor, --profile, --island, --cross, --gaps, --route, --vias, --simulate-vias, or --selftest")
    if not args.nav or (any(getattr(args, name) for name in mesh_actions) and not args.xi):
        parser.error("--nav and --xi are required")
    if args.simulate_vias is not None and not args.nav:
        parser.error("--simulate-vias needs --nav")
    if args.step <= 0 or args.margin < 0 or args.n < 1 or args.limit < 1 or args.leg <= 0:
        parser.error("step and --leg must be positive, margin >= 0, --n and --limit at least 1")
    try:
        nav = load_nav(args.nav)
        xi = load_xi(args.xi) if args.xi else None
    except ParseError as exc:
        print(f"mesh-profile: {exc}", file=sys.stderr)
        return 2
    except OSError as exc:
        print(f"mesh-profile: cannot parse mesh {exc.filename}: {exc.strerror}", file=sys.stderr)
        return 2
    if xi is not None:
        print_preamble(nav, xi)
    for spots in args.floor or []:
        _finite(spots)
        x, z, y = spots[0]
        print_floor(xi, nav, x, z, args.near if y is None else y)
        print_used_floor(nav, "point", x, z, y, SNAP_REPORT)
    for spots in args.island or []:
        _finite(spots)
        print_island(nav, *spots[0])
    for spots in args.profile or []:
        _finite(spots)
        (x1, z1, y1), (x2, z2, y2) = spots
        print(f"== profile {label_at(x1, z1, y1)} -> {label_at(x2, z2, y2)} step {f2(args.step)} ==")
        print_used_ground(xi, "start", x1, z1, y1)
        samples = sample_segment(xi, nav, x1, z1, x2, z2, args.step, args.near if y1 is None else y1)
        print_samples(samples, args.near)
        print_summary(samples)
        if y2 is not None:
            last = samples[-1]["chosen"]
            ended = "no floor" if last is None else f"floor y={f2(last.y)} ({f2(abs(last.y - y2))} off)"
            print(f"end height y={f2(y2)}: the profile ends on {ended}; it follows the ground and does not aim at a height")
    for spots in args.cross or []:
        _finite(spots)
        (x1, z1, y1), (x2, z2, y2) = spots
        near_a = args.near if y1 is None else y1
        # An end without a height keeps its own navmesh hint when only the start has one.
        near_b = y2 if y2 is not None else args.near if args.near is not None else hint_y(nav, x2, z2, None)
        walk = walk_between(xi, nav, x1, z1, x2, z2, args.margin, near_a, args.limit, near_b)
        print_walk(walk, x1, z1, x2, z2, args.margin, y1, y2)
        print_used_ground(xi, "A", x1, z1, y1)
        print_used_ground(xi, "B", x2, z2, y2)
    for spots in args.gaps or []:
        _finite(spots)
        (x1, z1, y1), (x2, z2, y2) = spots
        print_gaps(xi, nav, x1, z1, x2, z2, args.n, args.separate, y1, y2)
    use_drops = False if args.no_drops or args.drops == "none" else args.drops
    for spots in args.route or []:
        _finite(spots)
        (x1, z1, y1), (x2, z2, y2) = spots
        print_route(nav, x1, z1, x2, z2, use_drops, y1, y2)
    for spots in args.vias or []:
        _finite(spots)
        (x1, z1, y1), (x2, z2, y2) = spots
        print_vias(nav, x1, z1, x2, z2, args.leg, use_drops, y1, y2, args.ratio, args.any_piece)
    if args.simulate_vias is not None:
        return simulate_vias(nav, args.simulate_vias)
    return 0


def _quad(x0: float, z0: float, x1: float, z1: float, y0: float, y1: float | None = None) -> list[tuple[float, float, float]]:
    height = y0 if y1 is None else y1
    return [(x0, y0, z0), (x1, y0, z0), (x1, height, z1), (x0, height, z1)]


def build_nav_bytes(tiles: list[dict], orig: tuple[float, float, float], tile_size: float, climb: float = 1.0) -> bytes:
    payloads = []
    for tile in tiles:
        polys = tile["polys"]
        offmesh = tile.get("off")
        ground_n = len(polys)
        vert_blob = bytearray()
        poly_blob = bytearray()
        detail_blob = bytearray()
        tri_blob = bytearray()
        vert_count = 0
        tri_cursor = 0
        for poly in polys:
            ids = []
            for vert in poly["verts"]:
                dx, dy, dz = vert[0], -vert[1], -vert[2]
                vert_blob += struct.pack("<fff", dx, dy, dz)
                ids.append(vert_count)
                vert_count += 1
            neis = list(poly["neis"])
            vc = len(ids)
            vids = ids + [0] * (6 - vc)
            ns = neis + [0] * (6 - vc)
            poly_blob += struct.pack("<I6H6HHBB", 0xFFFFFFFF, *vids, *ns, 1, vc, 63)
            fan = max(0, vc - 2)
            detail_blob += struct.pack("<IIBB2x", 0, tri_cursor, 0, fan)
            for index in range(1, vc - 1):
                tri_blob += struct.pack("<BBBB", 0, index, index + 1, 0)
                tri_cursor += 1
        off_blob = b""
        off_count = 0
        if offmesh is not None:
            start, end = offmesh["start"], offmesh["end"]
            # Two extra verts so the off-mesh poly is well formed. Landing uses the connection positions.
            for vert in (start, end):
                vert_blob += struct.pack("<fff", vert[0], -vert[1], -vert[2])
                vert_count += 1
            ids = [vert_count - 2, vert_count - 1] + [0, 0, 0, 0]
            poly_blob += struct.pack("<I6H6HHBB", 0xFFFFFFFF, *ids, 0, 0, 0, 0, 0, 0, 1, 2, (1 << 6) | 63)
            pos = (start[0], -start[1], -start[2], end[0], -end[1], -end[2])
            off_blob = struct.pack("<6ffHBBI", *pos, offmesh.get("rad", 1.0), ground_n, 1, 0xFF, 0)
            off_count = 1
        poly_count = ground_n + off_count
        max_links = 1
        sections = [
            vert_blob,
            poly_blob,
            b"\x00" * (LINK_BYTES * max_links),
            detail_blob,
            b"",
            tri_blob,
            b"",
            off_blob,
        ]
        # Pad each section the way Detour aligns them.
        sizes = [
            align4(12 * vert_count),
            align4(POLY_BYTES * poly_count),
            align4(LINK_BYTES * max_links),
            align4(DETAIL_BYTES * ground_n),
            0,
            align4(4 * tri_cursor),
            0,
            align4(OFFMESH_BYTES * off_count),
        ]
        body = bytearray()
        for raw, size in zip(sections, sizes):
            body += raw
            if len(raw) < size:
                body += b"\x00" * (size - len(raw))
        header = struct.pack(
            "<iiiiiI9i3f3f3ff",
            TILE_MAGIC,
            TILE_VERSION,
            tile["tx"],
            tile["ty"],
            0,
            0,
            poly_count,
            vert_count,
            max_links,
            ground_n,
            0,
            tri_cursor,
            0,
            off_count,
            ground_n,
            2.0,
            0.0,
            climb,
            orig[0] + tile["tx"] * tile_size,
            -40.0,
            orig[2] + tile["ty"] * tile_size,
            orig[0] + (tile["tx"] + 1) * tile_size,
            0.0,
            orig[2] + (tile["ty"] + 1) * tile_size,
            1.0,
        )
        if len(header) != HEADER_BYTES:
            raise RuntimeError(f"tile header packed to {len(header)}")
        payloads.append(header + body)
    out = bytearray()
    out += struct.pack("<iii3fffii", SET_MAGIC, SET_VERSION, len(payloads), *orig, tile_size, tile_size, 64, 1024)
    for payload in payloads:
        out += struct.pack("<II", 1, len(payload))
        out += payload
    return bytes(out)


def build_xi_bytes(tris: list[tuple]) -> bytes:
    grid = 48
    verts: list[tuple[float, float, float]] = []
    indices: list[int] = []
    metas = bytearray()
    for tri in tris:
        base = len(verts)
        verts.extend(tri[:3])
        indices.extend((base, base + 1, base + 2))
        material = tri[3]
        barrier = 1 if tri[4] else 0
        metas.append((material & 0x0F) | (barrier << 4))
    block = bytearray(struct.pack("<HHHH", len(verts), len(indices) // 3, 1 if any(tri[4] for tri in tris) else 0, 0))
    for x, y, z in verts:
        block += struct.pack("<fff", x, y, z)
    for index in indices:
        block += struct.pack("<H", index)
    while len(block) % 4:
        block.append(0)
    block += metas
    place = struct.pack("<I9f3f", 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0)
    cell_count = grid * grid
    header_size = 20
    table_size = cell_count * 4
    block_off = header_size + table_size
    place_off = block_off + len(block)
    cells_off = place_off + len(place)
    cell_blob = struct.pack("<IHII", 0, 1, block_off, place_off)
    out = bytearray(struct.pack("<HHIIHHI", grid, grid, block_off, place_off, 1, 1, 0))
    for index in range(cell_count):
        out += struct.pack("<I", cells_off + index * len(cell_blob))
    out += block
    out += place
    out += cell_blob * cell_count
    return zlib.compress(bytes(out))


def _tri(verts: list[tuple[float, float, float]], material: int = 2, barrier: bool = False) -> list[tuple]:
    return [
        (verts[0], verts[1], verts[2], material, barrier),
        (verts[0], verts[2], verts[3], material, barrier),
    ]


def selftest() -> int:
    rule_selftest()

    def check(cond: bool, message: str) -> None:
        if not cond:
            raise SystemExit(f"selftest failed: {message}")

    height = closest_height(0.5, 0.5, (0, 5, 0), (2, 5, 0), (0, 5, 2))
    check(height is not None and abs(height - 5) < 1e-4, f"flat height {height}")
    check(closest_height(3, 3, (0, 5, 0), (2, 5, 0), (0, 5, 2)) is None, "outside triangle")
    check(closest_height(0, 0, (0, 0, 0), (0, 1, 0), (0, 0, 1)) is None, "vertical triangle")
    dist, _s, _t = seg_seg(0, 0, 2, 0, 0, 1, 2, 1)
    check(abs(dist - 1) < 1e-6, f"parallel distance {dist}")
    check(
        portals_touch((32, -10, 0), (32, -10, 4), (32, -10, 4), (32, -10, 0), 4, 1.0),
        "portal slabs should meet",
    )
    check(
        not portals_touch((32, -10, 0), (32, -10, 4), (32, -10, 10), (32, -10, 14), 4, 1.0),
        "separated portal slabs met",
    )
    check(
        not portals_touch((32, -10, 0), (32, -10, 4), (32, -14, 0), (32, -14, 4), 4, 1.0),
        "a 4-yalm step is not a portal at climb 1",
    )
    check(
        portals_touch((0, -10, 32), (4, -10, 32), (4, -10, 32), (0, -10, 32), 6, 1.0),
        "z portal slabs should meet",
    )
    try:
        load_nav("bad.nav", b"not a navmesh, really")
    except ParseError as exc:
        check("cannot parse" in str(exc), str(exc))
    else:
        check(False, "bad navmesh was accepted")
    try:
        load_xi("bad.ximesh", b"not zlib")
    except ParseError as exc:
        check("cannot parse" in str(exc) and "zlib" in str(exc), str(exc))
    else:
        check(False, "bad ximesh was accepted")

    south = _quad(-0.05, -0.05, 4.05, 4.05, 10)
    north = _quad(-0.05, 7.95, 4.05, 12.05, 10)
    ramp = _quad(19.5, -0.5, 22.5, 6.5, 9.8, 12.6)
    link_a = _quad(40, 0, 44, 4, 10)
    link_b = _quad(44, 0, 48, 4, 10)
    # Poly 3 edge 1 faces poly 4; poly 4 edge 3 faces back. Neighbour values are index + 1.
    polys = [
        {"verts": south, "neis": [0, 0, 0, 0]},
        {"verts": north, "neis": [0, 0, 0, 0]},
        {"verts": ramp, "neis": [0, 0, 0, 0]},
        {"verts": link_a, "neis": [0, 5, 0, 0]},
        {"verts": link_b, "neis": [0, 0, 0, 4]},
    ]
    nav_bytes = build_nav_bytes([{"tx": 0, "ty": 0, "polys": polys}], (-16.0, -40.0, -32.0), 128.0)
    wall = [
        ((2.5, 5, 19), (2.5, 5, 25), (2.5, 3, 19), 5, False),
        ((2.5, 5, 25), (2.5, 3, 25), (2.5, 3, 19), 5, False),
    ]
    stacked = _tri(_quad(60, 0, 63, 4, 10), 1) + _tri(_quad(60, 0, 63, 4, 20), 5)
    barrier = _tri(_quad(70, 0, 72, 2, 8), 5, True)
    xi_tris = (
        _tri(south)
        + _tri(north)
        + _tri(ramp)
        + _tri(link_a)
        + _tri(link_b)
        + _tri(_quad(-0.05, 19.95, 5.05, 24.05, 5), 3)
        + wall
        + stacked
        + barrier
    )
    xi_bytes = build_xi_bytes(xi_tris)
    nav = load_nav("synthetic.nav", nav_bytes)
    xi = load_xi("synthetic.ximesh", xi_bytes)
    floors = xi.floors_at(2, 2)
    check(any(abs(floor.y - 10) < 0.05 and not floor.barrier for floor in floors), f"south floor {[(f.y, f.name()) for f in floors]}")
    check(xi.floors_at(2, 6) == [], "gap should have no floor")
    hits = nav.hits_at(2, 2)
    check(hits and abs(hits[0]["y"] - 10) < 0.05 and hits[0]["included"], f"nav height {hits}")
    south_hit = resolve_hit(nav, 2, 2)
    north_hit = resolve_hit(nav, 2, 10)
    check(south_hit is not None and north_hit is not None, "island points missed the mesh")
    assert south_hit is not None and north_hit is not None
    check(nav.root(south_hit["gid"], "ground") != nav.root(north_hit["gid"], "ground"), "gap squares joined")
    check(nav.stats(south_hit["gid"], "ground")["count"] == 1, "south poly count")
    link_l = resolve_hit(nav, 42, 2)
    link_r = resolve_hit(nav, 46, 2)
    check(link_l is not None and link_r is not None, "linked squares missed")
    assert link_l is not None and link_r is not None
    check(nav.root(link_l["gid"], "ground") == nav.root(link_r["gid"], "ground"), "internal edge did not join")
    check(nav.stats(link_l["gid"], "ground")["count"] == 2, "linked count")
    both = xi.floors_at(61.5, 2)
    check(len(both) == 2 and abs(both[0].y - 10) < 0.05 and abs(both[1].y - 20) < 0.05, f"layers {[(f.y) for f in both]}")
    picked = server_pick(both, 19)
    check(picked is not None and abs(picked.y - 20) < 0.05, "query pick")
    barred = xi.floors_at(71, 1)
    check(len(barred) == 1 and barred[0].barrier and 5 in barred[0].materials, f"barrier {[(f.y, f.name()) for f in barred]}")
    check(xi.walkable_at(71, 1) == [], "barrier was walkable")
    gap_walk = walk_between(xi, nav, 2, 2, 2, 10, 8, None, 20000)
    check(not gap_walk.ok, "walked across the gap")
    ramp_walk = walk_between(xi, nav, 21, 0, 21, 6, 4, None, 20000)
    check(ramp_walk.ok, f"ramp failed: {ramp_walk.reason}")
    check(ramp_walk.worst <= 0.45, f"ramp worst {ramp_walk.worst}")
    check(len(ramp_walk.waypoints) == 2, f"ramp waypoints {ramp_walk.waypoints}")
    steep = walk_between(xi, nav, 31, 0, 31, 4, 4, None, 20000)
    check(not steep.ok, "steep ramp was accepted")
    wall_walk = walk_between(xi, nav, 1, 22, 4, 22, 4, None, 20000)
    check(not wall_walk.ok, "walked through the wall")
    along = walk_between(xi, nav, 1, 22, 1, 23, 2, None, 20000)
    check(along.ok, f"floor beside the wall failed: {along.reason}")
    samples = sample_segment(xi, nav, 2, 2, 2, 10, 1, None)
    check(any(sample["chosen"] is None for sample in samples), "profile missed the hole")
    pairs = closest_pairs(nav.borders[nav.root(south_hit["gid"], "ground")], nav.borders[nav.root(north_hit["gid"], "ground")], 3, 2)
    check(pairs and abs(pairs[0]["gap"] - 3.9) < 0.2, f"gap distance {pairs[:1]}")

    portal_left = {"verts": [(28, 10, 0), (32, 10, 0), (32, 10, -4), (28, 10, -4)], "neis": [0, EXT_LINK | 0, 0, 0]}
    portal_right = {"verts": [(32, 10, 0), (36, 10, 0), (36, 10, -4), (32, 10, -4)], "neis": [0, 0, 0, EXT_LINK | 4]}
    portal = load_nav(
        "portal.nav",
        build_nav_bytes(
            [
                {"tx": 0, "ty": 0, "polys": [portal_left]},
                {"tx": 1, "ty": 0, "polys": [portal_right]},
            ],
            (0.0, -20.0, -8.0),
            32.0,
        ),
    )
    p0 = resolve_hit(portal, 30, -2)
    p1 = resolve_hit(portal, 34, -2)
    check(p0 is not None and p1 is not None, f"portal points missed {p0} {p1}")
    assert p0 is not None and p1 is not None
    check(portal.root(p0["gid"], "ground") == portal.root(p1["gid"], "ground"), "tile portal did not join")

    jumped = load_nav(
        "jump.nav",
        build_nav_bytes(
            [
                {
                    "tx": 0,
                    "ty": 0,
                    "polys": [
                        {"verts": south, "neis": [0, 0, 0, 0]},
                        {"verts": north, "neis": [0, 0, 0, 0]},
                    ],
                    "off": {"start": (2, 10, 2), "end": (2, 10, 10), "rad": 1.0},
                }
            ],
            (-16.0, -40.0, -32.0),
            128.0,
        ),
    )
    j0 = resolve_hit(jumped, 2, 2)
    j1 = resolve_hit(jumped, 2, 10)
    check(j0 is not None and j1 is not None, "jump squares missed")
    assert j0 is not None and j1 is not None
    check(jumped.root(j0["gid"], "ground") != jumped.root(j1["gid"], "ground"), "drop link joined the ground islands")
    check(jumped.root(j0["gid"], "full") == jumped.root(j1["gid"], "full"), "drop link was ignored")

    def share_edge(
        a0: tuple[float, float, float],
        a1: tuple[float, float, float],
        b0: tuple[float, float, float],
        b1: tuple[float, float, float],
    ) -> bool:
        def same(p: tuple[float, float, float], q: tuple[float, float, float]) -> bool:
            return abs(p[0] - q[0]) < 1e-4 and abs(p[2] - q[2]) < 1e-4

        return (same(a0, b0) and same(a1, b1)) or (same(a0, b1) and same(a1, b0))

    def link_quads(quads: list[list[tuple[float, float, float]]]) -> list[dict]:
        polys = [{"verts": quad, "neis": [0, 0, 0, 0]} for quad in quads]
        for i, left in enumerate(quads):
            for edge in range(4):
                a0 = left[edge]
                a1 = left[(edge + 1) % 4]
                for j, right in enumerate(quads):
                    if i == j:
                        continue
                    for other in range(4):
                        if share_edge(a0, a1, right[other], right[(other + 1) % 4]):
                            polys[i]["neis"][edge] = j + 1
        return polys

    u_cells = [(x, 0, x + 10, 10) for x in (0, 10, 20, 30)]
    u_cells += [(30, z, 40, z + 10) for z in (10, 20, 30, 40)]
    u_cells += [(x, 40, x + 10, 50) for x in (20, 10, 0)]
    u_quads = [_quad(x0, z0, x1, z1, 10) for x0, z0, x1, z1 in u_cells]
    u_polys = link_quads(u_quads)
    u_nav = load_nav("u.nav", build_nav_bytes([{"tx": 0, "ty": 0, "polys": u_polys}], (0.0, -20.0, -64.0), 64.0))
    u_route, _u_gids, _u_corridor, _u_centers = find_route(u_nav, 4, 4, 4, 44, False)
    check(u_route.ok, f"U route failed: {u_route.why}")
    check(len(u_route.polyline) <= 8, f"U string pull fell back to centres ({len(u_route.polyline)} points)")
    check(u_route.straight > 30 and u_route.length > u_route.straight * 1.5 and u_route.length < 100, f"U route did not go around {u_route.length} {u_route.straight}")
    check(u_route.furthest is not None and u_route.furthest[0] > 25 and u_route.side > 10, f"U furthest {u_route.furthest} side {u_route.side}")
    hole = [point for point in u_route.polyline if point[0] < 29.5 and 10.5 < point[2] < 39.5]
    check(not hole, f"U route entered the hole {hole[:3]}")
    u_vias = find_vias(u_nav, 4, 4, 4, 44, 150, False)
    check(u_vias.ok and u_vias.points, f"U vias failed: {u_vias.why}")
    check(all(gap >= 3.0 - 1e-6 for gap in u_vias.clearance), f"U via clearance {u_vias.clearance}")
    check(
        all(leg.path <= 150.01 and leg.ratio <= 1.2501 for leg in u_vias.legs),
        f"U legs {[(leg.path, leg.ratio) for leg in u_vias.legs]}",
    )
    for via in u_vias.points:
        on = locate_poly(u_nav, via[0], via[2])
        check(on is not None and u_nav.root(on[0].gid, "ground") == u_nav.root(_u_gids[0], "ground"), f"via off the main island {via}")
    u_drop = load_nav(
        "u-drop.nav",
        build_nav_bytes(
            [{"tx": 0, "ty": 0, "polys": u_polys, "off": {"start": (4, 10, 4), "end": (4, 10, 44), "rad": 1.0}}],
            (0.0, -20.0, -64.0),
            64.0,
        ),
    )
    dropped, _, _, _ = find_route(u_drop, 4, 4, 4, 44, True)
    around, _, _, _ = find_route(u_drop, 4, 4, 4, 44, False)
    back, _, _, _ = find_route(u_drop, 4, 44, 4, 4, "one-way")
    climbed, _, _, _ = find_route(u_drop, 4, 44, 4, 4, True)
    check(climbed.ok and climbed.length < 55, f"a two-way drop was not climbed {climbed.length}")
    check(dropped.ok and dropped.length < 55, f"drop shortcut {dropped.length} {dropped.why}")
    check(around.ok and around.length > 70, f"--no-drops still went around {around.length}")
    check(back.ok and back.length > 70, f"one-way drop was used in reverse {back.length}")
    args = build_parser().parse_args(["--floor", "-2.5", "3", "--nav", "a.nav", "--xi", "b.ximesh", "--leg", "80"])
    check(args.floor == [[(-2.5, 3.0, None)]] and args.leg == 80.0, f"negative parse {args.floor} {args.leg}")
    args = build_parser().parse_args(["--route", "-1.5,-2,3", "-4", "-5", "--route", "1", "2", "3", "4", "--no-drops"])
    check(args.route == [[(-1.5, 3.0, -2.0), (-4.0, -5.0, None)], [(1.0, 2.0, None), (3.0, 4.0, None)]], f"height parse {args.route}")
    for bad in (["--floor", "1"], ["--floor", "1", "2", "3"], ["--floor", "1,2"], ["--route", "1,2,3"], ["--vias", "1", "2", "x", "4"]):
        with contextlib.redirect_stderr(io.StringIO()):
            try:
                build_parser().parse_args(bad)
            except SystemExit:
                continue
        check(False, f"{bad} was accepted")

    # Two floors at one point: a ledge (y -20) cut off over the ground (y 0) that has the road, and a floor just beside.
    floors_nav = load_nav(
        "floors.nav",
        build_nav_bytes(
            [
                {
                    "tx": 0,
                    "ty": 0,
                    "polys": [
                        {"verts": _quad(0, 0, 10, 10, 0), "neis": [0, 2, 0, 0]},
                        {"verts": _quad(10, 0, 20, 10, 0), "neis": [0, 0, 0, 1]},
                        {"verts": _quad(0, 0, 8, 10, -20), "neis": [0, 0, 0, 0]},
                    ],
                }
            ],
            (0.0, -40.0, -64.0),
            64.0,
        ),
    )
    check(resolve_hit(floors_nav, 4, 4)["y"] == -20.0, "no height no longer takes the top floor")
    check(resolve_hit(floors_nav, 4, 4, -5)["y"] == 0.0, "height -5 did not take the ground")
    check(resolve_hit(floors_nav, 4, 4, -14)["y"] == -20.0, "height -14 did not take the ledge")
    check(locate_poly(floors_nav, 9, 4, -20)[1] == -20.0, "the ledge one yalm beside the point was not taken by height")
    check(resolve_hit(floors_nav, 9, 4, -20)["y"] == 0.0, "a floor past the small extent was taken")
    check(not find_route(floors_nav, 4, 4, 16, 4, True)[0].ok, "the ledge has a way off")
    check(find_route(floors_nav, 4, 4, 16, 4, True, -5)[0].ok, "the ground start found no route")
    under = find_route(floors_nav, 4, 4, 16, 4, True, -5)[0]
    check(all(point[1] == 0.0 for point in under.polyline) and abs(under.length - 12.0) < 0.01, f"the road took the ledge height {under.polyline}")
    check(not find_route(floors_nav, 16, 4, 4, 4, True, None, -19)[0].ok, "the end height was ignored")
    shown = io.StringIO()
    with contextlib.redirect_stdout(shown):
        print_route(floors_nav, 4, 4, 16, 4, True, -5)
        print_island(floors_nav, 4, 4, -5)
    check("start height y=-5.00: used floor y=0.00 (5.00 off)" in shown.getvalue(), shown.getvalue())
    check("floors at the point: -20.00, 0.00" in shown.getvalue() and "polys=2 " in shown.getvalue(), shown.getvalue())
    with tempfile.TemporaryDirectory() as folder:
        nav_path = Path(folder) / "t.nav"
        xi_path = Path(folder) / "t.ximesh"
        nav_path.write_bytes(nav_bytes)
        xi_path.write_bytes(xi_bytes)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = main(["--nav", str(nav_path), "--xi", str(xi_path), "--floor", "2", "2", "--near", "10"])
        text = out.getvalue()
        check(code == 0, f"cli floor status {code}")
        check("y grows downward" in text and "10.00" in text and "query" in text, text)
        err = io.StringIO()
        nav_path.write_bytes(b"XXXX")
        with contextlib.redirect_stderr(err):
            code = main(["--nav", str(nav_path), "--xi", str(xi_path), "--floor", "0", "0"])
        check(code == 2 and "cannot parse" in err.getvalue(), err.getvalue())
    print("selftest ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
