#include "NavDebugDraw.h"

#include "NavBoundsTiles.h"
#include "NavMeshState.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Navigation/NavDebugGeometry.h>
#include <Navigation/NavDebugGeometryOptions.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Debug/LineBatcher.h>

// navmesh 그리기다(Docs/Design/Navigation 9.5절). 색·굵기·link 모양은 UE
// NavMeshRenderingComponent.cpp의 값과 식이다.
namespace rocks::navigation {

namespace {

constexpr Color PolygonEdgeColor(16, 16, 16, 32);
constexpr Color TriangleEdgeColor(255, 255, 255);
constexpr Color TileBoundsColor(255, 255, 64);
constexpr Color UnloadedTileColor(128, 128, 128);
constexpr Color FailedLinkColor(64, 64, 64);
constexpr Color UnknownAreaColor(255, 0, 0);

constexpr float ThinLine = 0.0f;
constexpr float PolygonEdgeThickness = 1.1f;
constexpr float BoundaryThickness = 4.0f;
constexpr float LinkThickness = 2.0f;

// 올리는 높이에 더하는 agent 반경의 비율이다. 반경이 다른 navmesh가 같은 높이에 겹치지 않는다.
constexpr double AgentRadiusOffsetRatio = 0.1;

constexpr double LinkArcHeight = 0.4;
constexpr int LinkArcSegments = 4;
// 한 방향 link의 호를 옮기는 간격이다. 반대로 놓인 두 link가 겹치지 않는다.
constexpr double LinkSeparation = 3.0;
constexpr double LinkArrowSize = 30.0;
// 화살촉이 호의 끝 기울기를 따르도록 반대쪽 끝을 올리는 비율이다.
constexpr double LinkArrowLift = 1.333;
constexpr int LinkEndSides = 16;
constexpr float NoLifeTime = 0.0f;

Color Half(Color color) noexcept {
    return Color(static_cast<uint8>(color.r / 2), static_cast<uint8>(color.g / 2),
                 static_cast<uint8>(color.b / 2), color.a);
}

Color ThreeQuarters(Color color) noexcept {
    const auto scaled = [](uint8 value) noexcept {
        return static_cast<uint8>(value / 4 + value / 2);
    };
    return Color(scaled(color.r), scaled(color.g), scaled(color.b), color.a);
}

double Squared(double value) noexcept {
    return value * value;
}

// navmesh 하나를 그린다.
class NavMeshPainter {
public:
    NavMeshPainter(const NavMesh& navMesh, const NavDebugDrawOptions& options, const Vec3d& viewer,
                   LineBatcher& out) noexcept
        : navMesh_(navMesh), state_(*NavMeshInternal::StateOf(navMesh)), options_(options),
          viewer_(viewer), out_(out), geometry_(NavigationAllocator()) {
        if (options.offset != 0.0) {
            lift_.z = options.offset +
                      static_cast<double>(navMesh.Agent().radius) * AgentRadiusOffsetRatio;
        }
    }

    Result<void> Draw() noexcept {
        Array<NavTileCoord> tiles(NavigationAllocator());
        if (HasReach()) {
            if (auto listed = navMesh_.AppendTileCoordsNear(viewer_, Reach(), tiles); !listed) {
                return listed;
            }
        }

        for (const NavTileCoord tile : tiles) {
            if (auto drawn = DrawTile(tile); !drawn) {
                return drawn;
            }
        }

        if (options_.tileBounds && HasReach()) {
            DrawUnloadedTiles();
        }

        return Result<void>::Success();
    }

private:
    // 선 거리보다 먼 tile도 보는가다.
    bool LooksFar() const noexcept {
        return options_.polygons || options_.farLines;
    }

    // tile을 보는 거리다. 0이면 모두다.
    double Reach() const noexcept {
        if (!LooksFar()) {
            return options_.distance;
        }

        return options_.fillDistance == 0.0 ? 0.0
                                            : math::Max(options_.distance, options_.fillDistance);
    }

    // Reach의 0은 모두라는 뜻이므로, 아무것도 보지 않는 설정을 가려낸다.
    bool HasReach() const noexcept {
        return LooksFar() || options_.distance > 0.0;
    }

    double DistanceSquaredTo(NavTileCoord tile) const noexcept {
        return TileDistanceSquared(tile, state_.origin, static_cast<double>(state_.plan.tileWidth),
                                   viewer_);
    }

    bool IsNear(const Vec3d& point) const noexcept {
        return Squared(point.x - viewer_.x) + Squared(point.y - viewer_.y) <
               Squared(options_.distance);
    }

    Color AreaColor(uint8 area) const noexcept {
        const NavAreaTable& areas = navMesh_.Areas();
        return areas.IsDefined(area) ? areas.Definition(area).drawColor : UnknownAreaColor;
    }

    void Line(const Vec3d& start, const Vec3d& end, Color color, float thickness) noexcept {
        if (IsNear(start) && IsNear(end)) {
            out_.DrawLine(start, end, color, DebugDepthGroup::World, thickness);
        } else if (options_.farLines) {
            out_.DrawLine(start, end, color, DebugDepthGroup::Foreground, ThinLine);
        }
    }

    Result<void> DrawTile(NavTileCoord tile) noexcept {
        const double distanceSquared = DistanceSquaredTo(tile);
        const bool drawsLines = options_.farLines || distanceSquared <= Squared(options_.distance);
        const bool fills = options_.polygons && (options_.fillDistance == 0.0 ||
                                                 distanceSquared <= Squared(options_.fillDistance));
        NavDebugGeometryOptions parts;
        parts.triangles = fills || (drawsLines && options_.triangleEdges);
        parts.polyEdges = drawsLines && options_.polygonEdges;
        parts.boundaryEdges = drawsLines && options_.boundaries;
        parts.links = drawsLines && (options_.links || options_.failedLinks);
        geometry_.Clear();
        if (auto extracted = navMesh_.AppendDebugGeometry(tile, parts, geometry_); !extracted) {
            return extracted;
        }

        if (fills) {
            DrawPolygons();
        }

        if (drawsLines) {
            DrawTileLines(tile);
        }

        return Result<void>::Success();
    }

    void DrawPolygons() noexcept {
        for (const NavDebugTriangle& triangle : geometry_.triangles) {
            out_.DrawTriangle(triangle.a + lift_, triangle.b + lift_, triangle.c + lift_,
                              AreaColor(triangle.area), DebugDepthGroup::World, NoLifeTime,
                              LineBatcherNoBatchId);
        }
    }

    void DrawTileLines(NavTileCoord tile) noexcept {
        if (options_.triangleEdges) {
            for (const NavDebugTriangle& triangle : geometry_.triangles) {
                const Vec3d a = triangle.a + lift_;
                const Vec3d b = triangle.b + lift_;
                const Vec3d c = triangle.c + lift_;
                Line(a, b, TriangleEdgeColor, ThinLine);
                Line(b, c, TriangleEdgeColor, ThinLine);
                Line(c, a, TriangleEdgeColor, ThinLine);
            }
        }

        for (const NavDebugEdge& edge : geometry_.polyEdges) {
            Line(edge.start + lift_, edge.end + lift_, PolygonEdgeColor, PolygonEdgeThickness);
        }

        const Color boundaryColor = Half(AreaColor(NavAreaDefault));
        for (const NavDebugEdge& edge : geometry_.boundaryEdges) {
            Line(edge.start + lift_, edge.end + lift_, boundaryColor, BoundaryThickness);
        }

        for (const NavDebugLink& link : geometry_.links) {
            if (options_.failedLinks ||
                (options_.links && link.startAttached && link.endAttached)) {
                DrawLink(link);
            }
        }

        if (options_.tileBounds) {
            const dtMeshTile* data = state_.mesh->getTileAt(tile.x, tile.y, 0);
            const double middle =
                (static_cast<double>(data->header->bmin[1]) + data->header->bmax[1]) / 2.0;
            OutlineTile(tile, state_.origin.z + middle, TileBoundsColor);
        }
    }

    void OutlineTile(NavTileCoord tile, double height, Color color) noexcept {
        const Box<double> area =
            TileAreaOf(tile, state_.origin, static_cast<double>(state_.plan.tileWidth));
        const Vec3d corners[] = {
            Vec3d(area.min.x, area.min.y, height), Vec3d(area.max.x, area.min.y, height),
            Vec3d(area.max.x, area.max.y, height), Vec3d(area.min.x, area.max.y, height)};
        constexpr usize count = sizeof(corners) / sizeof(corners[0]);
        for (usize i = 0; i < count; ++i) {
            Line(corners[i], corners[(i + 1) % count], color, ThinLine);
        }
    }

    // 스트리밍 셀이 아직 올라오지 않은 tile이다. 데이터가 없으므로 navmesh 경계의 가운데 높이에
    // 그린다.
    void DrawUnloadedTiles() noexcept {
        if (state_.unloadedTiles.IsEmpty() || state_.bounds.IsEmpty()) {
            return;
        }

        double lowest = state_.bounds[0].min.z;
        double highest = state_.bounds[0].max.z;
        for (const Box<double>& box : state_.bounds) {
            lowest = math::Min(lowest, box.min.z);
            highest = math::Max(highest, box.max.z);
        }

        const double reach = options_.farLines ? Reach() : options_.distance;
        const bool all = options_.farLines && reach == 0.0;
        for (const uint64 key : state_.unloadedTiles) {
            const NavTileCoord tile = TileOfKey(key);
            if (all || DistanceSquaredTo(tile) <= Squared(reach)) {
                OutlineTile(tile, (lowest + highest) / 2.0, UnloadedTileColor);
            }
        }
    }

    void DrawLink(const NavDebugLink& link) noexcept {
        const Vec3d start = link.start + lift_;
        const Vec3d end = link.end + lift_;
        const bool usable = link.startAttached || (link.bidirectional && link.endAttached);
        const Color color = usable ? ThreeQuarters(AreaColor(link.area)) : FailedLinkColor;
        DrawLinkArc(start, end, link.bidirectional, color);

        const Vec3d arrowLift(0.0, 0.0, (end - start).Length() * LinkArrowLift);
        DrawArrowHead(end, start + arrowLift, color);
        if (link.bidirectional) {
            DrawArrowHead(start, end + arrowLift, color);
        }

        if (!usable) {
            return;
        }

        if (link.bidirectional && !link.startAttached) {
            DrawFailedEnd(start, link.radius);
        }

        if (!link.endAttached) {
            DrawFailedEnd(end, link.radius);
        }
    }

    void DrawLinkArc(const Vec3d& start, const Vec3d& end, bool bidirectional,
                     Color color) noexcept {
        const Vec3d span = end - start;
        const double height = span.Length() * LinkArcHeight;
        const double direction = span.z > 0.0 ? 1.0 : span.z < 0.0 ? -1.0 : 0.0;
        const double shift =
            bidirectional ? 0.0 : direction * (LinkSeparation + LinkThickness) / 2.0;
        Vec3d previous = start;
        for (int i = 1; i <= LinkArcSegments; ++i) {
            const double along = static_cast<double>(i) / LinkArcSegments;
            Vec3d point = start + span * along;
            point.z += height * (1.0 - Squared(along * 2.0 - 1.0));
            point.z += i < LinkArcSegments ? shift : 0.0;
            Line(previous, point, color, LinkThickness);
            previous = point;
        }
    }

    void DrawArrowHead(const Vec3d& tip, const Vec3d& from, Color color) noexcept {
        const Vec3d back = (from - tip).NormalizedOr(Vec3d()) * LinkArrowSize;
        const Vec3d side = Cross(Vec3d(0.0, 1.0, 0.0), back) / 3.0;
        Line(tip, tip + back + side, color, LinkThickness);
        Line(tip, tip + back - side, color, LinkThickness);
    }

    // 붙지 못한 끝을 붙일 다각형을 찾은 범위(반경, 단 높이)의 원기둥으로 표시한다.
    void DrawFailedEnd(const Vec3d& center, double radius) noexcept {
        const Vec3d up(0.0, 0.0, static_cast<double>(navMesh_.Agent().maxStepHeight));
        Vec3d previous = center + Vec3d(radius, 0.0, 0.0);
        for (int i = 1; i <= LinkEndSides; ++i) {
            const double angle = math::TwoPi<double> * i / LinkEndSides;
            const Vec3d next =
                center + Vec3d(math::Cos(angle) * radius, math::Sin(angle) * radius, 0.0);
            Line(previous - up, next - up, FailedLinkColor, ThinLine);
            Line(previous + up, next + up, FailedLinkColor, ThinLine);
            Line(previous - up, previous + up, FailedLinkColor, ThinLine);
            previous = next;
        }
    }

    const NavMesh& navMesh_;
    const NavMesh::State& state_;
    const NavDebugDrawOptions& options_;
    const Vec3d viewer_;
    LineBatcher& out_;
    NavDebugGeometry geometry_;
    Vec3d lift_;
};

} // namespace

Result<void> DrawNavMesh(const NavMesh& navMesh, const NavDebugDrawOptions& options,
                         const Vec3d& viewer, LineBatcher& out) noexcept {
    return navMesh.IsValid() ? NavMeshPainter(navMesh, options, viewer, out).Draw()
                             : Result<void>::Success();
}

} // namespace rocks::navigation
