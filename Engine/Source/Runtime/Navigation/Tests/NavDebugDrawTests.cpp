// navmesh 디버그 표시 시험이다(Docs/Design/Navigation 9.5·9.9절 NV8a): 칸마다의 색·굵기·높이, 거리
// 규칙, link 모양, 상한, CVar와 agent 고르기, 스트리밍 셀, 접점이 없는 World.
#include "../Private/NavDebugDraw.h"
#include "../Private/NavDebugDrawOptions.h"
#include "../Private/NavMeshState.h"
#include "NavLevelAttachFixture.h"
#include "NavStreamedLevelFixture.h"
#include "NavTestGeometry.h"

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavDebugGeometry.h>
#include <Navigation/NavDebugGeometryOptions.h>
#include <Navigation/NavMesh.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>

namespace rocks::test::nav_debug_draw_tests_file {

using namespace nav_streamed_level_fixture;
using nav_test_geometry::AddFloor;
using nav_test_geometry::BuildDefault;
using navigation::DrawNavMesh;
using navigation::NavDebugDrawOptions;
using navigation::NavRebuildingTiles;

namespace {

constexpr double FloorHalf = 900.0;
// 기본 올리는 높이 10에 agent 반경 34의 1/10을 더한 값(cm)이다.
constexpr double DefaultLift = 13.4;
constexpr double LiftTolerance = 1.0e-4;
constexpr double DefaultDistance = 5000.0;

constexpr Color FillColor(140, 255, 0, 164);
constexpr Color BoundaryColor(70, 127, 0, 164);
constexpr Color PolygonEdgeColor(16, 16, 16, 32);
constexpr Color TriangleEdgeColor(255, 255, 255);
constexpr Color TileBoundsColor(255, 255, 64);
constexpr Color UnloadedTileColor(128, 128, 128);
constexpr Color FailedLinkColor(64, 64, 64);
constexpr Color ForbiddenColor(0, 0, 0);
// Obstacle area 색 (127, 51, 0)의 3/4이다.
constexpr Color LinkColor(94, 37, 0);

constexpr float BoundaryThickness = 4.0f;
constexpr float PolygonEdgeThickness = 1.1f;
constexpr float LinkThickness = 2.0f;
constexpr usize LinkArcLines = 4;
constexpr usize ArrowLines = 2;
constexpr usize FailedEndLines = 48;
constexpr usize LinesPerTile = 4;

const Vec3d Center(0.0, 0.0, 0.0);

NavMesh Floor() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0);
    return BuildDefault(geometry,
                        Bounds(-FloorHalf, -FloorHalf, -200.0, FloorHalf, FloorHalf, 600.0));
}

// 모든 칸을 끈 값이다.
NavDebugDrawOptions Nothing() noexcept {
    NavDebugDrawOptions options;
    options.polygons = false;
    options.boundaries = false;
    options.links = false;
    return options;
}

usize CountLines(const LineBatcher& lines, Color color) noexcept {
    usize count = 0;
    for (const BatchedLine& line : lines.Lines()) {
        count += line.color == color ? 1u : 0u;
    }

    return count;
}

// 모든 선이 이 색·굵기·깊이 그룹인지다.
bool AllLines(const LineBatcher& lines, Color color, float thickness,
              DebugDepthGroup group) noexcept {
    for (const BatchedLine& line : lines.Lines()) {
        if (line.color != color || line.thickness != thickness || line.depthGroup != group) {
            return false;
        }
    }

    return !lines.Lines().IsEmpty();
}

NavDebugGeometry Extract(Allocator& allocator, const NavMesh& navMesh) noexcept {
    NavDebugGeometry geometry(allocator);
    Array<NavTileCoord> tiles(allocator);
    CHECK(navMesh.AppendTileCoordsNear(Center, 0.0, tiles));
    for (const NavTileCoord tile : tiles) {
        CHECK(navMesh.AppendDebugGeometry(tile, NavDebugGeometryOptions{}, geometry));
    }

    return geometry;
}

} // namespace

TEST(NavDebugDraw_DefaultsFillAndOutline) {
    const NavMesh navMesh = Floor();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    REQUIRE(DrawNavMesh(navMesh, NavDebugDrawOptions{}, NavRebuildingTiles{}, Center, lines));
    const NavDebugGeometry geometry = Extract(allocator, navMesh);
    REQUIRE(lines.Triangles().Size() == geometry.triangles.Size());
    REQUIRE(lines.Lines().Size() == geometry.boundaryEdges.Size());
    CHECK(AllLines(lines, BoundaryColor, BoundaryThickness, DebugDepthGroup::World));
    for (usize i = 0; i < geometry.triangles.Size(); ++i) {
        const BatchedTriangle& drawn = lines.Triangles()[i];
        CHECK(drawn.color == FillColor && drawn.depthGroup == DebugDepthGroup::World);
        CHECK(math::Abs(drawn.a.z - geometry.triangles[i].a.z - DefaultLift) <= LiftTolerance);
    }

    CHECK(math::Abs(lines.Lines()[0].start.z - geometry.boundaryEdges[0].start.z - DefaultLift) <=
          LiftTolerance);

    // 0이면 반경의 몫도 더하지 않는다.
    lines.Flush();
    NavDebugDrawOptions flat;
    flat.offset = 0.0;
    REQUIRE(DrawNavMesh(navMesh, flat, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.Triangles()[0].a == geometry.triangles[0].a);
    CHECK(lines.Lines()[0].start == geometry.boundaryEdges[0].start);
}

TEST(NavDebugDraw_EachPartAlone) {
    const NavMesh navMesh = Floor();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    REQUIRE(DrawNavMesh(navMesh, Nothing(), NavRebuildingTiles{}, Center, lines));
    CHECK(lines.IsEmpty());

    NavDebugDrawOptions options = Nothing();
    options.polygons = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.Lines().IsEmpty() && !lines.Triangles().IsEmpty());
    const usize triangles = lines.Triangles().Size();
    lines.Flush();

    options = Nothing();
    options.boundaries = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.Triangles().IsEmpty());
    CHECK(AllLines(lines, BoundaryColor, BoundaryThickness, DebugDepthGroup::World));
    lines.Flush();

    options = Nothing();
    options.polygonEdges = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.Triangles().IsEmpty());
    CHECK(AllLines(lines, PolygonEdgeColor, PolygonEdgeThickness, DebugDepthGroup::World));
    lines.Flush();

    options = Nothing();
    options.triangleEdges = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.Triangles().IsEmpty() && lines.Lines().Size() == triangles * 3);
    CHECK(AllLines(lines, TriangleEdgeColor, 0.0f, DebugDepthGroup::World));
    lines.Flush();

    options = Nothing();
    options.tileBounds = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.Lines().Size() == navMesh.TileCount() * LinesPerTile);
    CHECK(AllLines(lines, TileBoundsColor, 0.0f, DebugDepthGroup::World));
}

// 선 거리 밖의 선은 그리지 않는다. 면은 면 거리를 따로 따른다.
TEST(NavDebugDraw_DistanceRules) {
    const NavMesh navMesh = Floor();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    const Vec3d far(FloorHalf + DefaultDistance * 2.0, 0.0, 0.0);
    REQUIRE(DrawNavMesh(navMesh, NavDebugDrawOptions{}, NavRebuildingTiles{}, far, lines));
    CHECK(lines.Lines().IsEmpty() && !lines.Triangles().IsEmpty());
    lines.Flush();

    REQUIRE(DrawNavMesh(navMesh, NavDebugDrawOptions{}, NavRebuildingTiles{}, Center, lines));
    const usize boundaries = lines.Lines().Size();
    CHECK(boundaries > 0);
    lines.Flush();

    // 높이는 거리에 들지 않는다.
    REQUIRE(DrawNavMesh(navMesh, NavDebugDrawOptions{}, NavRebuildingTiles{},
                        Vec3d(0.0, 0.0, 1.0e6), lines));
    CHECK(lines.Lines().Size() == boundaries);
    lines.Flush();

    // 면 거리 밖의 tile은 선만 그린다.
    const Vec3d beside(FloorHalf + 1000.0, 0.0, 0.0);
    NavDebugDrawOptions shortFill;
    shortFill.fillDistance = 100.0;
    REQUIRE(DrawNavMesh(navMesh, shortFill, NavRebuildingTiles{}, beside, lines));
    CHECK(lines.Triangles().IsEmpty() && lines.Lines().Size() == boundaries);
    lines.Flush();

    const Vec3d veryFar(1.0e6, 0.0, 0.0);
    REQUIRE(DrawNavMesh(navMesh, NavDebugDrawOptions{}, NavRebuildingTiles{}, veryFar, lines));
    CHECK(lines.IsEmpty());

    // 0이면 거리와 상관없이 채운다.
    NavDebugDrawOptions unlimited;
    unlimited.fillDistance = 0.0;
    REQUIRE(DrawNavMesh(navMesh, unlimited, NavRebuildingTiles{}, veryFar, lines));
    CHECK(!lines.Triangles().IsEmpty() && lines.Lines().IsEmpty());
    lines.Flush();

    // 선 거리가 0이고 면을 끄면 볼 것이 없다.
    NavDebugDrawOptions blind;
    blind.polygons = false;
    blind.tileBounds = true;
    blind.distance = 0.0;
    REQUIRE(DrawNavMesh(navMesh, blind, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.IsEmpty());
}

// 거리의 경계에 걸친 바닥은 양 끝이 모두 안인 선만 그린다.
TEST(NavDebugDraw_BothEndsMustBeNear) {
    const NavMesh navMesh = Floor();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    NavDebugDrawOptions options = Nothing();
    options.boundaries = true;
    options.distance = 1200.0;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Vec3d(FloorHalf, 0.0, 0.0), lines));
    const auto inside = [&](const Vec3d& point) noexcept {
        const double dx = point.x - FloorHalf;
        return dx * dx + point.y * point.y < options.distance * options.distance;
    };
    CHECK(AllLines(lines, BoundaryColor, BoundaryThickness, DebugDepthGroup::World));
    for (const BatchedLine& line : lines.Lines()) {
        CHECK(inside(line.start) && inside(line.end));
    }

    LineBatcher all(allocator);
    options.distance = DefaultDistance;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Vec3d(FloorHalf, 0.0, 0.0), all));
    options.distance = 1200.0;
    usize near = 0;
    for (const BatchedLine& line : all.Lines()) {
        near += inside(line.start) && inside(line.end) ? 1u : 0u;
    }

    CHECK(lines.Lines().Size() == near && near < all.Lines().Size());
}

namespace {

constexpr double UpperFloorHeight = 200.0;
const Vec3d LinkStart(500.0, 800.0, 0.0);
const Vec3d LinkEnd(500.0, -300.0, UpperFloorHeight);

NavMesh LinkedFloors(bool upperFloor, bool bidirectional) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 100.0, 200.0, 900.0, 900.0, 0.0);
    if (upperFloor) {
        (void)AddFloor(geometry, 100.0, -900.0, 900.0, -200.0, UpperFloorHeight);
    }

    NavOffMeshLink link;
    link.start = LinkStart;
    link.end = LinkEnd;
    link.bidirectional = bidirectional;
    link.area = NavAreaObstacle;
    (void)geometry.AddLink(link);
    return BuildDefault(geometry, Bounds(-1000.0, -1000.0, -100.0, 1000.0, 1000.0, 400.0));
}

} // namespace

TEST(NavDebugDraw_LinkShape) {
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    NavDebugDrawOptions options = Nothing();
    options.links = true;
    const NavMesh twoWay = LinkedFloors(true, true);
    REQUIRE(twoWay.IsValid());
    REQUIRE(DrawNavMesh(twoWay, options, NavRebuildingTiles{}, Center, lines));
    REQUIRE(lines.Lines().Size() == LinkArcLines + ArrowLines * 2);
    CHECK(AllLines(lines, LinkColor, LinkThickness, DebugDepthGroup::World));
    // 호는 두 끝을 잇고 가운데가 길이의 0.4배만큼 높다.
    const Vec3d start = lines.Lines()[0].start;
    const Vec3d end = lines.Lines()[LinkArcLines - 1].end;
    for (usize i = 1; i < LinkArcLines; ++i) {
        CHECK(lines.Lines()[i].start == lines.Lines()[i - 1].end);
    }

    const double length = (end - start).Length();
    const Vec3d top = lines.Lines()[1].end;
    CHECK(math::Abs(top.z - (start.z + end.z) / 2.0 - length * 0.4) <= LiftTolerance);
    // 화살촉은 두 끝에서 시작하고, 길이는 30과 그 1/3의 빗변이다.
    CHECK((lines.Lines()[LinkArcLines].start - end).Length() <= LiftTolerance);
    CHECK((lines.Lines()[LinkArcLines + ArrowLines].start - start).Length() <= LiftTolerance);
    const BatchedLine& arrow = lines.Lines()[LinkArcLines];
    const double arrowLength = (arrow.end - arrow.start).Length();
    CHECK(arrowLength >= 30.0 && arrowLength <= 30.0 * math::Sqrt(1.0 + 1.0 / 9.0) + LiftTolerance);

    lines.Flush();
    const NavMesh oneWay = LinkedFloors(true, false);
    REQUIRE(oneWay.IsValid());
    REQUIRE(DrawNavMesh(oneWay, options, NavRebuildingTiles{}, Center, lines));
    REQUIRE(lines.Lines().Size() == LinkArcLines + ArrowLines);
    // 올라가는 한 방향 link는 호가 2.5 cm 높다.
    CHECK(math::Abs(lines.Lines()[1].end.z - top.z - 2.5) <= LiftTolerance);
}

// 시작점의 tile이 선 거리 밖이어도 거리 안에 든 도막은 그린다.
TEST(NavDebugDraw_LinkReachesIntoRange) {
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    const NavMesh navMesh = LinkedFloors(true, false);
    REQUIRE(navMesh.IsValid());
    NavDebugDrawOptions options = Nothing();
    options.links = true;
    // 시작점의 tile은 y가 0 이상이고, 끝점 쪽 도막만 거리 안이다.
    const Vec3d viewer(LinkEnd.x, LinkEnd.y - 1000.0, 0.0);
    options.distance = 1290.0;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, viewer, lines));
    REQUIRE(!lines.Lines().IsEmpty() && lines.Lines().Size() < LinkArcLines + ArrowLines);
    for (const BatchedLine& line : lines.Lines()) {
        CHECK(line.start.y < 0.0 && line.end.y < 0.0);
    }

    options.distance = 0.0;
    lines.Flush();
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, viewer, lines));
    CHECK(lines.IsEmpty());
}

// 시작점이 붙지 못한 한 방향 link는 쓸 수 없으므로 회색이고, 찾은 범위는 그리지 않는다.
TEST(NavDebugDraw_UnusableOneWayLinkIsGray) {
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, 100.0, 200.0, 900.0, 900.0, 0.0) &&
            AddFloor(geometry, 100.0, -900.0, 900.0, -200.0, UpperFloorHeight));
    NavOffMeshLink link;
    link.start = Vec3d(500.0, 60.0, 0.0);
    link.end = LinkEnd;
    link.bidirectional = false;
    link.area = NavAreaObstacle;
    REQUIRE(geometry.AddLink(link));
    const NavMesh navMesh =
        BuildDefault(geometry, Bounds(-1000.0, -1000.0, -100.0, 1000.0, 1000.0, 400.0));
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    NavDebugDrawOptions options = Nothing();
    options.failedLinks = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.Lines().Size() == LinkArcLines + ArrowLines);
    CHECK(AllLines(lines, FailedLinkColor, LinkThickness, DebugDepthGroup::World));
}

TEST(NavDebugDraw_FailedLinksOnlyWhenAsked) {
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    const NavMesh navMesh = LinkedFloors(false, true);
    REQUIRE(navMesh.IsValid());
    NavDebugDrawOptions options = Nothing();
    options.links = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.IsEmpty());

    options.failedLinks = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(CountLines(lines, LinkColor) == LinkArcLines + ArrowLines * 2);
    CHECK(CountLines(lines, FailedLinkColor) == FailedEndLines);
    CHECK(lines.Lines().Size() == LinkArcLines + ArrowLines * 2 + FailedEndLines);
}

// 삼각형 상한에 닿으면 가까운 tile이 남는다.
TEST(NavDebugDraw_LimitKeepsNearestTile) {
    const NavMesh navMesh = Floor();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    for (uint32 i = 1; i < LineBatcherMaxTriangles; ++i) {
        lines.DrawTriangle(Center, Center, Center, Color::Red(), DebugDepthGroup::World, 0.0f,
                           LineBatcherNoBatchId);
    }

    const Vec3d corners[] = {Vec3d(FloorHalf, FloorHalf, 0.0), Vec3d(-FloorHalf, -FloorHalf, 0.0)};
    for (const Vec3d& corner : corners) {
        LineBatcher copy(allocator);
        for (const BatchedTriangle& triangle : lines.Triangles()) {
            copy.DrawTriangle(triangle.a, triangle.b, triangle.c, triangle.color,
                              triangle.depthGroup, 0.0f, LineBatcherNoBatchId);
        }

        REQUIRE(DrawNavMesh(navMesh, NavDebugDrawOptions{}, NavRebuildingTiles{}, corner, copy));
        REQUIRE(copy.Triangles().Size() == LineBatcherMaxTriangles);
        const BatchedTriangle& last = copy.Triangles()[LineBatcherMaxTriangles - 1];
        CHECK(last.color == FillColor);
        CHECK(last.a.x * corner.x >= 0.0 && last.a.y * corner.y >= 0.0);
    }
}

TEST(NavDebugDraw_EmptyNavMeshDrawsNothing) {
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    CHECK(DrawNavMesh(NavMesh(), NavDebugDrawOptions{}, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.IsEmpty());
}

namespace {

bool Run(AttachFixture& fixture, StringView line) noexcept {
    rocks::config::ConfigContext& context = fixture.settings.Context();
    return context.ExecuteConsoleLine(line, nullptr) && context.Sync();
}

} // namespace

#if ROCKS_DEBUG_DRAWING
namespace {

// 공급자를 원점의 view로 부른 결과다.
const LineBatcher& Drawn(AttachFixture& fixture) noexcept {
    LineBatchSubsystem& lines = *fixture.world->GetSubsystem<LineBatchSubsystem>();
    const DebugDrawView view;
    lines.DrawSources(&view);
    return lines.SourceBatcher();
}

} // namespace

TEST(NavDebugDraw_CVarTurnsWorldDrawingOn) {
    AttachFixture fixture(DebugDrawWorld{});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    REQUIRE(fixture.Navigation().AgentNavMesh(0).IsValid());
    CHECK(Drawn(fixture).IsEmpty());

    REQUIRE(Run(fixture, "navigation.draw true"));
    CHECK(!Drawn(fixture).Triangles().IsEmpty());
    CHECK(AllLines(Drawn(fixture), BoundaryColor, BoundaryThickness, DebugDepthGroup::World));

    fixture.world->SetPaused(true);
    REQUIRE(fixture.Tick());
    CHECK(!Drawn(fixture).IsEmpty());
    fixture.world->SetPaused(false);

    // 칸마다의 CVar가 그 칸에 닿는다.
    REQUIRE(Run(fixture, "navigation.draw_polygons false"));
    CHECK(Drawn(fixture).Triangles().IsEmpty());
    REQUIRE(Run(fixture, "navigation.draw_boundaries false"));
    CHECK(Drawn(fixture).IsEmpty());
    REQUIRE(Run(fixture, "navigation.draw_polygon_edges true"));
    CHECK(AllLines(Drawn(fixture), PolygonEdgeColor, PolygonEdgeThickness, DebugDepthGroup::World));
    REQUIRE(Run(fixture, "navigation.draw_polygon_edges false"));
    REQUIRE(Run(fixture, "navigation.draw_triangle_edges true"));
    CHECK(AllLines(Drawn(fixture), TriangleEdgeColor, 0.0f, DebugDepthGroup::World));
    REQUIRE(Run(fixture, "navigation.draw_triangle_edges false"));
    REQUIRE(Run(fixture, "navigation.draw_tile_bounds true"));
    CHECK(AllLines(Drawn(fixture), TileBoundsColor, 0.0f, DebugDepthGroup::World));
    const usize allBounds = Drawn(fixture).Lines().Size();
    REQUIRE(Run(fixture, "navigation.draw_distance 1000"));
    const usize nearBounds = Drawn(fixture).Lines().Size();
    CHECK(nearBounds > 0 && nearBounds < allBounds);

    REQUIRE(Run(fixture, "navigation.draw_polygons true"));
    const usize allTriangles = Drawn(fixture).Triangles().Size();
    const double lifted = Drawn(fixture).Triangles()[0].a.z;
    REQUIRE(Run(fixture, "navigation.draw_offset 0"));
    CHECK(math::Abs(lifted - Drawn(fixture).Triangles()[0].a.z - DefaultLift) <= LiftTolerance);
    REQUIRE(Run(fixture, "navigation.draw_fill_distance 500"));
    CHECK(Drawn(fixture).Triangles().Size() < allTriangles);

    REQUIRE(Run(fixture, "navigation.draw false"));
    CHECK(Drawn(fixture).IsEmpty());
}

TEST(NavDebugDraw_ChoosesAgent) {
    AttachFixture fixture(DebugDrawWorld{.layer = StringView(WalkerRunnerLayer)});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    REQUIRE(fixture.Navigation().AgentCount() == 2);
    REQUIRE(Run(fixture, "navigation.draw true"));
    const usize walker = Drawn(fixture).Triangles().Size();
    REQUIRE(Run(fixture, "navigation.draw_agent 1"));
    const usize runner = Drawn(fixture).Triangles().Size();
    CHECK(walker > 0 && runner > 0);
    REQUIRE(Run(fixture, "navigation.draw_agent -1"));
    CHECK(Drawn(fixture).Triangles().Size() == walker + runner);
    // 없는 agent다.
    REQUIRE(Run(fixture, "navigation.draw_agent 2"));
    CHECK(Drawn(fixture).IsEmpty());
}

TEST(NavDebugDraw_EditorWorldFollowsTheSameDistances) {
    AttachFixture fixture(DebugDrawWorld{.kind = WorldKind::Editor});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.Navigation().Rebuild());
    REQUIRE(Run(fixture, "navigation.draw true"));
    LineBatchSubsystem& lines = *fixture.world->GetSubsystem<LineBatchSubsystem>();
    const DebugDrawView far{Vec3d(WideFloorHalf + DefaultDistance * 2.0, 0.0, 0.0)};
    lines.DrawSources(&far);
    CHECK(lines.SourceBatcher().Lines().IsEmpty() && !lines.SourceBatcher().Triangles().IsEmpty());
    CHECK(AllLines(Drawn(fixture), BoundaryColor, BoundaryThickness, DebugDepthGroup::World));
}

// 셀이 오르내리면 다음 그리기에 바로 보이고, 올라오지 않은 tile은 회색 변이다.
TEST(NavDebugDraw_FollowsStreamedCells) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready && split.cells.Size() == QuadrantCount);
    AttachFixture fixture(DebugDrawWorld{});
    REQUIRE(fixture.ready && !fixture.AdoptMain(split.main.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(Run(fixture, "navigation.draw true") &&
            Run(fixture, "navigation.draw_tile_bounds true"));
    CHECK(Drawn(fixture).Triangles().IsEmpty());
    CHECK(CountLines(Drawn(fixture), UnloadedTileColor) == split.TileCount() * LinesPerTile);

    const auto boundaryLength = [&]() noexcept {
        double length = 0.0;
        for (const BatchedLine& line : Drawn(fixture).Lines()) {
            length += line.color == BoundaryColor ? (line.end - line.start).Length() : 0.0;
        }

        return length;
    };
    ObjectHandle cells[QuadrantCount];
    for (usize cell = 0; cell < QuadrantCount; ++cell) {
        cells[cell] = AdoptCellOf(fixture, split, cell);
        REQUIRE(!cells[cell].IsNull());
    }

    // 이웃 셀과 맞닿는 자리에 경계 변이 있는가다.
    const auto hasInnerBoundary = [&]() noexcept {
        for (const BatchedLine& line : Drawn(fixture).Lines()) {
            const Vec3d middle = (line.start + line.end) * 0.5;
            if (line.color == BoundaryColor &&
                math::Max(math::Abs(middle.x), math::Abs(middle.y)) < WideFloorHalf * 0.75) {
                return true;
            }
        }

        return false;
    };
    CHECK(!hasInnerBoundary());
    // 레벨이 가져온 tile에는 지은 시간이 없다.
    const NavMesh::State& state = *NavMeshInternal::StateOf(fixture.Navigation().AgentNavMesh(0));
    CHECK(state.tileBuildNanoseconds.Count() == 0);
    const double whole = boundaryLength();
    const usize wholeTriangles = Drawn(fixture).Triangles().Size();
    CHECK(whole > 0.0 && CountLines(Drawn(fixture), UnloadedTileColor) == 0);
    CHECK(CountLines(Drawn(fixture), TileBoundsColor) == split.TileCount() * LinesPerTile);

    // 한 셀이 내려가면 이웃 셀과 이어졌던 변이 경계 변이 된다. 사분면이라 둘레의 길이는 같으므로
    // 이웃 자리의 변을 직접 본다.
    REQUIRE(fixture.world->DestroyLevel(cells[0]) && fixture.Tick());
    CHECK(Drawn(fixture).Triangles().Size() < wholeTriangles);
    CHECK(CountLines(Drawn(fixture), UnloadedTileColor) ==
          split.chunks[0].tiles.Size() * LinesPerTile);
    CHECK(hasInnerBoundary());
}

// 칠하기로 닫힌 smart link는 Null area 색으로, 금지를 보이면 검게 보인다.
TEST(NavDebugDraw_ClosedLinkUsesItsArea) {
    constexpr Color ClosedColor(28, 28, 28, 64);
    AttachFixture fixture(DebugDrawWorld{});
    REQUIRE(fixture.ready && fixture.AddFloors(NarrowBridge));
    const ObjectHandle link = SpawnSmartLevelLink(fixture, false);
    REQUIRE(!link.IsNull() && fixture.world->BeginPlay() && fixture.Tick());
    REQUIRE(Run(fixture, "navigation.draw true"));
    CHECK(CountLines(Drawn(fixture), ClosedColor) == LinkArcLines + ArrowLines * 2);
    REQUIRE(Run(fixture, "navigation.draw_forbidden true"));
    CHECK(CountLines(Drawn(fixture), ForbiddenColor) == LinkArcLines + ArrowLines * 2);
    CHECK(CountLines(Drawn(fixture), ClosedColor) == 0);
    REQUIRE(Run(fixture, "navigation.draw_forbidden false"));

    REQUIRE(fixture.world->With<NavLinkCustomComponent>(
        link, [](NavLinkCustomComponent& value) noexcept { value.SetEnabled(true); }));
    REQUIRE(fixture.Tick());
    CHECK(CountLines(Drawn(fixture), ClosedColor) == 0);
    REQUIRE(Run(fixture, "navigation.draw_boundaries false"));
    CHECK(Drawn(fixture).Lines().Size() == LinkArcLines + ArrowLines * 2);
}

TEST(NavDebugDraw_WorldWithoutSettingsStaysOff) {
    AttachFixture fixture(DebugDrawWorld{.configured = false});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    REQUIRE(fixture.Navigation().AgentNavMesh(0).IsValid());
    REQUIRE(Run(fixture, "navigation.draw true"));
    CHECK(Drawn(fixture).IsEmpty());
}
#endif

// 디버그 선 Subsystem이 없어도 내비게이션은 그대로 선다.
TEST(NavDebugDraw_WorldWithoutLineBatchStillNavigates) {
    AttachFixture fixture(DebugDrawWorld{.lines = false});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    CHECK(fixture.world->GetSubsystem<LineBatchSubsystem>() == nullptr);
    REQUIRE(Run(fixture, "navigation.draw true") && fixture.Tick());
    CHECK(HasFloorAt(fixture.Navigation(), RingPoint));
}

} // namespace rocks::test::nav_debug_draw_tests_file
