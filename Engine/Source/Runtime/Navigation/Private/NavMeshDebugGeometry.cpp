// navmesh에서 디버그 형상 꺼내기(Docs/Design/Navigation 9.4절 — UE
// FPImplRecastNavMesh::GetTilesDebugGeometry·GetTilePolyEdges).
#include <Navigation/NavDebugGeometry.h>
#include <Navigation/NavDebugGeometryOptions.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationAllocator.h>

#include "NavBoundsTiles.h"
#include "NavCoordinates.h"
#include "NavMeshState.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// detail 변의 끝이 다각형 변 위에 있다고 보는 수평 거리(cm)다(UE GetTilePolyEdges).
constexpr float DetailEdgeTolerance = 0.01f;
constexpr float DetailEdgeToleranceSquared = DetailEdgeTolerance * DetailEdgeTolerance;
constexpr int TriangleCorners = 3;
// detailTris 한 칸의 byte 수(정점 셋, 변 표지)다.
constexpr unsigned int DetailTriangleStride = 4;
constexpr int VertexFloats = 3;
// int로 바꿔도 안전한 tile 번호 크기다.
constexpr double MaxTileIndex = 1.0e9;
// off-mesh 연결 다각형의 link가 시작·끝 정점에 붙은 변 번호다.
constexpr unsigned char LinkStartEdge = 0;
constexpr unsigned char LinkEndEdge = 1;

// 점에서 선분까지 수평 거리의 제곱이다.
float DistanceToSegmentSquared(const float* point, const float* a, const float* b) noexcept {
    const float dx = b[0] - a[0];
    const float dz = b[2] - a[2];
    const float lengthSquared = dx * dx + dz * dz;
    float t = dx * (point[0] - a[0]) + dz * (point[2] - a[2]);
    t = lengthSquared > 0.0f ? math::Clamp(t / lengthSquared, 0.0f, 1.0f) : 0.0f;
    const float offsetX = a[0] + t * dx - point[0];
    const float offsetZ = a[2] + t * dz - point[2];
    return offsetX * offsetX + offsetZ * offsetZ;
}

const float* PolyVertex(const dtMeshTile& tile, const dtPoly& poly, int corner) noexcept {
    return &tile.verts[static_cast<usize>(poly.verts[corner]) * VertexFloats];
}

// detail 삼각형 정점이다. 다각형 정점이거나 detail 정점이다.
const float* DetailVertex(const dtMeshTile& tile, const dtPoly& poly, const dtPolyDetail& detail,
                          unsigned char corner) noexcept {
    if (corner < poly.vertCount) {
        return PolyVertex(tile, poly, corner);
    }

    const usize vertex = static_cast<usize>(detail.vertBase) + corner - poly.vertCount;
    return &tile.detailVerts[vertex * VertexFloats];
}

const unsigned char* DetailTriangle(const dtMeshTile& tile, const dtPolyDetail& detail,
                                    int triangle) noexcept {
    return &tile.detailTris[(static_cast<usize>(detail.triBase) + static_cast<usize>(triangle)) *
                            DetailTriangleStride];
}

bool HasLinkAt(const dtMeshTile& tile, const dtPoly& poly, unsigned char edge) noexcept {
    for (unsigned int link = poly.firstLink; link != DT_NULL_LINK; link = tile.links[link].next) {
        if (tile.links[link].edge == edge) {
            return true;
        }
    }

    return false;
}

// 형상 꺼내기 하나의 입력과 결과다.
struct Extraction {
    const dtMeshTile& tile;
    // navmesh의 tile 자리 번호다.
    uint32 tileIndex;
    const Vec3d& origin;
    const navigation::NavFilterCosts& filter;
    const NavDebugGeometryOptions& options;
    NavDebugGeometry& out;
};

Result<void> AddTriangles(const Extraction& extraction, const dtPoly& poly,
                          const dtPolyDetail& detail) noexcept {
    const bool passable = extraction.filter.Passes(poly.flags, poly.getArea());
    for (int i = 0; i < detail.triCount; ++i) {
        const unsigned char* corners = DetailTriangle(extraction.tile, detail, i);
        Vec3d points[TriangleCorners];
        for (int corner = 0; corner < TriangleCorners; ++corner) {
            points[corner] = navigation::FromRecastPoint(
                DetailVertex(extraction.tile, poly, detail, corners[corner]), extraction.origin);
        }

        // 좌표 변환이 손잡이를 바꾸므로 감김을 뒤집는다(NavCoordinates.h).
        const NavDebugTriangle triangle{points[0], points[2], points[1], poly.getArea(), passable};
        if (auto added = extraction.out.triangles.TryPushBack(triangle); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 다각형 변 start→end 위에 놓인 detail 변을 out에 더한다.
Result<void> AddEdgePieces(const Extraction& extraction, const dtPoly& poly,
                           const dtPolyDetail& detail, const float* start, const float* end,
                           Array<NavDebugEdge>& out) noexcept {
    for (int i = 0; i < detail.triCount; ++i) {
        const unsigned char* corners = DetailTriangle(extraction.tile, detail, i);
        for (int edge = 0; edge < TriangleCorners; ++edge) {
            const int flags = dtGetDetailTriEdgeFlags(corners[TriangleCorners], edge);
            if ((flags & DT_DETAIL_EDGE_BOUNDARY) == 0) {
                continue;
            }

            const float* from = DetailVertex(extraction.tile, poly, detail, corners[edge]);
            const float* to =
                DetailVertex(extraction.tile, poly, detail, corners[(edge + 1) % TriangleCorners]);
            if (DistanceToSegmentSquared(from, start, end) >= DetailEdgeToleranceSquared ||
                DistanceToSegmentSquared(to, start, end) >= DetailEdgeToleranceSquared) {
                continue;
            }

            const NavDebugEdge piece{navigation::FromRecastPoint(from, extraction.origin),
                                     navigation::FromRecastPoint(to, extraction.origin)};
            if (auto added = out.TryPushBack(piece); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AddEdges(const Extraction& extraction, const dtPoly& poly, int polyIndex,
                      const dtPolyDetail& detail) noexcept {
    for (int edge = 0; edge < poly.vertCount; ++edge) {
        const unsigned short neighbor = poly.neis[edge];
        const bool inside = neighbor != 0 && (neighbor & DT_EXT_LINK) == 0;
        // 같은 tile 안의 변은 두 다각형이 나눠 가지므로 번호가 작은 쪽만 낸다(neis는 1부터다).
        if (inside && static_cast<int>(neighbor) - 1 < polyIndex) {
            continue;
        }

        const bool connected =
            inside || HasLinkAt(extraction.tile, poly, static_cast<unsigned char>(edge));
        if (connected ? !extraction.options.polyEdges : !extraction.options.boundaryEdges) {
            continue;
        }

        if (auto added =
                AddEdgePieces(extraction, poly, detail, PolyVertex(extraction.tile, poly, edge),
                              PolyVertex(extraction.tile, poly, (edge + 1) % poly.vertCount),
                              connected ? extraction.out.polyEdges : extraction.out.boundaryEdges);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddLink(const Extraction& extraction, const dtPoly& poly,
                     const dtOffMeshConnection& connection) noexcept {
    NavDebugLink link;
    link.start =
        navigation::FromRecastPoint(PolyVertex(extraction.tile, poly, 0), extraction.origin);
    link.end = navigation::FromRecastPoint(PolyVertex(extraction.tile, poly, 1), extraction.origin);
    link.radius = static_cast<double>(connection.rad);
    link.area = poly.getArea();
    link.bidirectional = (connection.flags & DT_OFFMESH_CON_BIDIR) != 0;
    link.startAttached = HasLinkAt(extraction.tile, poly, LinkStartEdge);
    link.endAttached = HasLinkAt(extraction.tile, poly, LinkEndEdge);
    link.passable = extraction.filter.Passes(poly.flags, poly.getArea());
    return extraction.out.links.TryPushBack(link);
}

Result<void> AddPolygon(const Extraction& extraction, const dtPoly& poly, int index) noexcept {
    NavDebugPolygon polygon;
    for (int corner = 0; corner < poly.vertCount; ++corner) {
        polygon.center += navigation::FromRecastPoint(PolyVertex(extraction.tile, poly, corner),
                                                      extraction.origin);
    }

    polygon.center /= static_cast<double>(poly.vertCount);
    polygon.tile = extraction.tileIndex;
    polygon.index = static_cast<uint32>(index);
    polygon.flags = poly.flags;
    polygon.area = poly.getArea();
    return extraction.out.polygons.TryPushBack(polygon);
}

Result<void> ExtractTile(const Extraction& extraction) noexcept {
    const dtMeshTile& tile = extraction.tile;
    const NavDebugGeometryOptions& options = extraction.options;
    for (int i = 0; i < tile.header->polyCount; ++i) {
        const dtPoly& poly = tile.polys[i];
        if (poly.getType() == DT_POLYTYPE_OFFMESH_CONNECTION) {
            if (options.links) {
                if (auto added =
                        AddLink(extraction, poly, tile.offMeshCons[i - tile.header->offMeshBase]);
                    !added) {
                    return added;
                }
            }

            continue;
        }

        if (options.polygons) {
            if (auto added = AddPolygon(extraction, poly, i); !added) {
                return added;
            }
        }

        const dtPolyDetail& detail = tile.detailMeshes[i];
        if (options.triangles) {
            if (auto added = AddTriangles(extraction, poly, detail); !added) {
                return added;
            }
        }

        if (options.polyEdges || options.boundaryEdges) {
            if (auto added = AddEdges(extraction, poly, i, detail); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

struct NearTile {
    double distanceSquared = 0.0;
    NavTileCoord coord;
};

// tile이 있고 point에서 distance 안이면 found에 더한다(distance 0은 모두).
Result<void> AddNearTile(const NavMesh::State& state, const dtMeshTile* tile, const Vec3d& point,
                         double distance, Array<NearTile>& found) noexcept {
    if (tile == nullptr || tile->header == nullptr) {
        return Result<void>::Success();
    }

    const NavTileCoord coord{tile->header->x, tile->header->y};
    const double squared = navigation::TileDistanceSquared(
        coord, state.origin, static_cast<double>(state.plan.tileWidth), point);
    return distance > 0.0 && squared > distance * distance
               ? Result<void>::Success()
               : found.TryPushBack(NearTile{squared, coord});
}

// 좌표 범위와 tile 자리 가운데 적은 쪽을 훑는다. 매 프레임 불리고 큰 맵은 자리가 수만 개다.
Result<void> ListNearTiles(const NavMesh::State& state, const Vec3d& point, double distance,
                           Array<NearTile>& found) noexcept {
    const dtNavMesh& mesh = *state.mesh;
    const Vec3d reach(distance, distance, 0.0);
    navigation::NavBoundsTiles range =
        navigation::TilesOf(Box<double>(point - reach, point + reach), state.origin,
                            static_cast<double>(state.plan.tileWidth));
    // 거리에 변만 닿는 tile은 이 범위의 한 칸 밖이다. 거리는 AddNearTile이 정확히 거른다.
    range.firstX -= 1.0;
    range.lastX += 1.0;
    range.firstY -= 1.0;
    range.lastY += 1.0;
    const double columns = range.lastX - range.firstX + 1.0;
    const double rows = range.lastY - range.firstY + 1.0;
    const bool indexable =
        math::Abs(range.firstX) <= MaxTileIndex && math::Abs(range.lastX) <= MaxTileIndex &&
        math::Abs(range.firstY) <= MaxTileIndex && math::Abs(range.lastY) <= MaxTileIndex;
    if (distance > 0.0 && indexable && columns * rows < static_cast<double>(mesh.getMaxTiles())) {
        for (int y = static_cast<int>(range.firstY); y <= static_cast<int>(range.lastY); ++y) {
            for (int x = static_cast<int>(range.firstX); x <= static_cast<int>(range.lastX); ++x) {
                if (auto added =
                        AddNearTile(state, mesh.getTileAt(x, y, 0), point, distance, found);
                    !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    for (int i = 0; i < mesh.getMaxTiles(); ++i) {
        if (auto added = AddNearTile(state, mesh.getTile(i), point, distance, found); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> NavMesh::AppendDebugGeometry(NavTileCoord coord,
                                          const NavDebugGeometryOptions& options,
                                          NavDebugGeometry& out) const noexcept {
    if (!IsValid()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const dtMeshTile* tile = state_->mesh->getTileAt(coord.x, coord.y, 0);
    if (tile == nullptr || tile->header == nullptr) {
        return Result<void>::Success();
    }

    const usize triangles = out.triangles.Size();
    const usize polyEdges = out.polyEdges.Size();
    const usize boundaryEdges = out.boundaryEdges.Size();
    const usize links = out.links.Size();
    const usize polygons = out.polygons.Size();
    const dtNavMesh& mesh = *state_->mesh;
    Result<void> extracted =
        ExtractTile(Extraction{*tile, mesh.decodePolyIdTile(mesh.getTileRef(tile)), state_->origin,
                               state_->filter.Costs(), options, out});
    if (!extracted) {
        (void)out.triangles.TryResize(triangles);
        (void)out.polyEdges.TryResize(polyEdges);
        (void)out.boundaryEdges.TryResize(boundaryEdges);
        (void)out.links.TryResize(links);
        (void)out.polygons.TryResize(polygons);
    }

    return extracted;
}

Result<void> NavMesh::AppendTileCoordsNear(const Vec3d& point, double distance,
                                           Array<NavTileCoord>& out) const noexcept {
    if (!IsValid()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!math::IsFinite(point.x) || !math::IsFinite(point.y) || !math::IsFinite(distance) ||
        distance < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<NearTile> found(NavigationAllocator());
    if (auto listed = ListNearTiles(*state_, point, distance, found); !listed) {
        return listed;
    }

    if (auto reserved = out.TryReserve(out.Size() + found.Size()); !reserved) {
        return reserved;
    }

    algo::Sort(found.View(), [](const NearTile& a, const NearTile& b) noexcept {
        return a.distanceSquared != b.distanceSquared
                   ? a.distanceSquared < b.distanceSquared
                   : navigation::TileCoordBefore(a.coord, b.coord);
    });
    for (const NearTile& tile : found) {
        (void)out.TryPushBack(tile.coord);
    }

    return Result<void>::Success();
}

} // namespace rocks
