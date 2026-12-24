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
constexpr Color RebuildingColor(255, 0, 0, 64);
constexpr Color ForbiddenColor(0, 0, 0);
// 지은 시간 단계의 색이다. 파랑에서 빨강까지 고르게 나눈 값이다.
constexpr Color BuildTimeColors[] = {Color(0, 0, 255, 140), Color(64, 0, 191, 140),
                                     Color(128, 0, 128, 140), Color(191, 0, 64, 140),
                                     Color(255, 0, 0, 140)};
constexpr usize BuildTimeColorCount = sizeof(BuildTimeColors) / sizeof(BuildTimeColors[0]);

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
// link는 시작점의 tile이 쥐고 끝점은 이웃 tile까지 간다. 선 거리에 걸친 link를 놓치지 않으려고 이
// 수만큼 먼 tile의 link도 본다.
constexpr double LinkSpanTiles = 2.0;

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

// navmesh 하나를 그린다.
class NavMeshPainter {
public:
    NavMeshPainter(const NavMesh& navMesh, const NavDebugDrawOptions& options,
                   const NavRebuildingTiles& rebuilding, const Vec3d& viewer,
                   LineBatcher& out) noexcept
        : navMesh_(navMesh), state_(*NavMeshInternal::StateOf(navMesh)), options_(options),
          rebuilding_(rebuilding), viewer_(viewer), out_(out), geometry_(NavigationAllocator()) {
        if (options.offset != 0.0) {
            lift_.z = options.offset +
                      static_cast<double>(navMesh.Agent().radius) * AgentRadiusOffsetRatio;
        }
    }

    Result<void> Draw() noexcept {
        if (options_.buildTimes) {
            MeasureBuildTimes();
        }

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
    // 면을 그릴 tile이 있을 수 있는가다. 다시 짓는 tile과 지은 시간은 polygons와 상관없이 그린다.
    bool FillsTiles() const noexcept {
        return options_.polygons || options_.buildTimes || !rebuilding_.IsEmpty();
    }

    // link를 보는 거리다.
    double LinkReach() const noexcept {
        return options_.distance > 0.0
                   ? options_.distance + LinkSpanTiles * static_cast<double>(state_.plan.tileWidth)
                   : 0.0;
    }

    // tile을 보는 거리다. 0이면 모두다.
    double Reach() const noexcept {
        if (!FillsTiles()) {
            return LinkReach();
        }

        return options_.fillDistance == 0.0 ? 0.0 : math::Max(LinkReach(), options_.fillDistance);
    }

    // Reach의 0은 모두라는 뜻이므로, 아무것도 보지 않는 설정을 가려낸다.
    bool HasReach() const noexcept {
        return FillsTiles() || options_.distance > 0.0;
    }

    // 지금 있는 tile의 가장 짧은 시간과 가장 긴 시간을 찾는다.
    void MeasureBuildTimes() noexcept {
        bool found = false;
        state_.tileBuildNanoseconds.ForEach([&](const uint64&, const uint64& nanoseconds) noexcept {
            shortestBuild_ = found ? math::Min(shortestBuild_, nanoseconds) : nanoseconds;
            longestBuild_ = found ? math::Max(longestBuild_, nanoseconds) : nanoseconds;
            found = true;
        });
    }

    Color BuildTimeColor(uint64 nanoseconds) const noexcept {
        if (longestBuild_ == shortestBuild_) {
            return BuildTimeColors[0];
        }

        const double ratio = static_cast<double>(nanoseconds - shortestBuild_) /
                             static_cast<double>(longestBuild_ - shortestBuild_);
        const auto step = static_cast<usize>(ratio * static_cast<double>(BuildTimeColorCount));
        return BuildTimeColors[math::Min(step, BuildTimeColorCount - 1)];
    }

    double DistanceSquaredTo(NavTileCoord tile) const noexcept {
        return TileDistanceSquared(tile, state_.origin, static_cast<double>(state_.plan.tileWidth),
                                   viewer_);
    }

    bool IsNear(const Vec3d& point) const noexcept {
        return math::Square(point.x - viewer_.x) + math::Square(point.y - viewer_.y) <
               math::Square(options_.distance);
    }

    Color AreaColor(uint8 area) const noexcept {
        const NavAreaTable& areas = navMesh_.Areas();
        return areas.IsDefined(area) ? areas.Definition(area).drawColor : UnknownAreaColor;
    }

    void Line(const Vec3d& start, const Vec3d& end, Color color, float thickness) noexcept {
        if (IsNear(start) && IsNear(end)) {
            out_.DrawLine(start, end, color, DebugDepthGroup::World, thickness);
        }
    }

    Result<void> DrawTile(NavTileCoord tile) noexcept {
        const double distanceSquared = DistanceSquaredTo(tile);
        const bool drawsLines = distanceSquared <= math::Square(options_.distance);
        const bool drawsLinks = distanceSquared <= math::Square(LinkReach());
        const bool isRebuilding = rebuilding_.Contains(tile);
        const uint64* buildTime =
            options_.buildTimes ? state_.tileBuildNanoseconds.Find(TileKeyOf(tile)) : nullptr;
        const bool fills = (options_.polygons || isRebuilding || buildTime != nullptr) &&
                           (options_.fillDistance == 0.0 ||
                            distanceSquared <= math::Square(options_.fillDistance));
        NavDebugGeometryOptions parts;
        parts.triangles = fills || (drawsLines && options_.triangleEdges);
        parts.polyEdges = drawsLines && options_.polygonEdges;
        parts.boundaryEdges = drawsLines && options_.boundaries;
        parts.links = drawsLinks && (options_.links || options_.failedLinks);
        geometry_.Clear();
        if (auto extracted = navMesh_.AppendDebugGeometry(tile, parts, geometry_); !extracted) {
            return extracted;
        }

        if (fills) {
            DrawPolygons(isRebuilding, buildTime);
        }

        if (drawsLines) {
            DrawTileLines(tile);
        }

        for (const NavDebugLink& link : geometry_.links) {
            if (options_.failedLinks ||
                (options_.links && link.startAttached && link.endAttached)) {
                DrawLink(link);
            }
        }

        return Result<void>::Success();
    }

    // 먼저 맞는 색을 쓴다: 다시 짓는 tile, 금지, 지은 시간, area(9.6절). polygons가 꺼져 있으면
    // tile 단위 색만 그린다.
    void DrawPolygons(bool isRebuilding, const uint64* buildTime) noexcept {
        for (const NavDebugTriangle& triangle : geometry_.triangles) {
            Color color = AreaColor(triangle.area);
            if (isRebuilding) {
                color = RebuildingColor;
            } else if (options_.polygons && options_.forbidden && !triangle.passable) {
                color = ForbiddenColor;
            } else if (buildTime != nullptr) {
                color = BuildTimeColor(*buildTime);
            }

            out_.DrawTriangle(triangle.a + lift_, triangle.b + lift_, triangle.c + lift_, color,
                              DebugDepthGroup::World, NoLifeTime, LineBatcherNoBatchId);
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

        for (const uint64 key : state_.unloadedTiles) {
            const NavTileCoord tile = TileOfKey(key);
            if (DistanceSquaredTo(tile) <= math::Square(options_.distance)) {
                OutlineTile(tile, (lowest + highest) / 2.0, UnloadedTileColor);
            }
        }
    }

    void DrawLink(const NavDebugLink& link) noexcept {
        const Vec3d start = link.start + lift_;
        const Vec3d end = link.end + lift_;
        const bool usable = link.startAttached || (link.bidirectional && link.endAttached);
        const Color color = !usable ? FailedLinkColor
                            : options_.forbidden && !link.passable
                                ? ForbiddenColor
                                : ThreeQuarters(AreaColor(link.area));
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
            point.z += height * (1.0 - math::Square(along * 2.0 - 1.0));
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
    const NavRebuildingTiles& rebuilding_;
    const Vec3d viewer_;
    LineBatcher& out_;
    NavDebugGeometry geometry_;
    Vec3d lift_;
    uint64 shortestBuild_ = 0;
    uint64 longestBuild_ = 0;
};

} // namespace

Result<void> DrawNavMesh(const NavMesh& navMesh, const NavDebugDrawOptions& options,
                         const NavRebuildingTiles& rebuilding, const Vec3d& viewer,
                         LineBatcher& out) noexcept {
    return navMesh.IsValid() ? NavMeshPainter(navMesh, options, rebuilding, viewer, out).Draw()
                             : Result<void>::Success();
}

} // namespace rocks::navigation
