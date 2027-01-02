// 디버그 표시의 나머지 자료 시험이다(Docs/Design/Navigation 9.6·9.9절 NV8b): 면 색의 차례, 다시
// 짓는 tile, 금지된 다각형과 link, 지은 시간, 입력 형상과 그 다시 쓰기, 요소 상자.
#include "../Private/NavDebugCollection.h"
#include "../Private/NavDebugDraw.h"
#include "../Private/NavDebugDrawOptions.h"
#include "../Private/NavDebugElements.h"
#include "../Private/NavDynamicState.h"
#include "../Private/NavMeshState.h"
#include "NavHeightfieldTestSupport.h"
#include "NavLevelAttachFixture.h"
#include "NavTestGeometry.h"
#include "NavTileJobGate.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavCollectWarnings.h>
#include <Navigation/NavDebugGeometry.h>
#include <Navigation/NavDebugGeometryOptions.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBuilder.h>
#include <Physics/PhysicsSettings.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>

namespace rocks::test::nav_debug_draw_inputs_tests_file {

using namespace nav_level_attach_fixture;
using nav_test_geometry::AddFloor;
using nav_test_geometry::BuildDefault;
using nav_tile_job_gate::GateOpener;
using nav_tile_job_gate::TestGate;
using nav_tile_job_gate::TileJobHooksScope;
using nav_tile_job_gate::TileWorkers;
using navigation::DrawNavMesh;
using navigation::NavDebugDrawOptions;
using navigation::NavRebuildingTiles;

namespace {

// 바닥 반 크기(cm)다. tile이 서른여섯이다.
constexpr double WideHalf = 2900.0;
constexpr double PaintHalf = 300.0;

constexpr Color FillColor(140, 255, 0, 164);
constexpr Color LowHeightColor(0, 0, 128);
constexpr Color RebuildingColor(255, 0, 0, 64);
constexpr Color ForbiddenColor(0, 0, 0);
constexpr Color GeometryColor(255, 255, 255, 40);
constexpr Color ElementColor(255, 255, 255);
constexpr Color StepColors[] = {Color(0, 0, 255, 140), Color(64, 0, 191, 140),
                                Color(128, 0, 128, 140), Color(191, 0, 64, 140),
                                Color(255, 0, 0, 140)};
constexpr usize StepCount = sizeof(StepColors) / sizeof(StepColors[0]);
constexpr usize BoxTriangles = 12;
constexpr usize BoxLines = 12;
// 붉게 두는 기본 시간 0.2초를 넘기는 Tick 수다.
constexpr usize TicksPastHighlight = 15;

const Vec3d Center(0.0, 0.0, 0.0);

// 가운데를 paint area로 칠한 바닥이다.
NavMesh PaintedFloor(uint8 paint) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -WideHalf, -WideHalf, WideHalf, WideHalf, 0.0);
    (void)geometry.AddBoxModifier(
        Bounds(-PaintHalf, -PaintHalf, -100.0, PaintHalf, PaintHalf, 100.0), Transform(), paint);
    return BuildDefault(geometry, Bounds(-WideHalf, -WideHalf, -200.0, WideHalf, WideHalf, 600.0));
}

NavDebugDrawOptions PolygonsOnly() noexcept {
    NavDebugDrawOptions options;
    options.boundaries = false;
    options.links = false;
    return options;
}

usize CountTriangles(const LineBatcher& lines, Color color) noexcept {
    usize count = 0;
    for (const BatchedTriangle& triangle : lines.Triangles()) {
        count += triangle.color == color ? 1u : 0u;
    }

    return count;
}

usize TriangleCountOf(const NavMesh& navMesh, NavTileCoord tile) noexcept {
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    CHECK(navMesh.AppendDebugGeometry(tile, NavDebugGeometryOptions{}, geometry));
    return geometry.triangles.Size();
}

Array<NavTileCoord> AllTiles(Allocator& allocator, const NavMesh& navMesh) noexcept {
    Array<NavTileCoord> tiles(allocator);
    CHECK(navMesh.AppendTileCoordsNear(Center, 0.0, tiles));
    return tiles;
}

} // namespace

TEST(NavDebugDraw_ForbiddenPolygonsAreBlack) {
    const NavMesh navMesh = PaintedFloor(NavAreaLowHeight);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    NavDebugDrawOptions options = PolygonsOnly();
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    const usize painted = CountTriangles(lines, LowHeightColor);
    const usize plain = CountTriangles(lines, FillColor);
    CHECK(painted > 0 && plain > 0 && painted + plain == lines.Triangles().Size());

    lines.Flush();
    options.forbidden = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(CountTriangles(lines, ForbiddenColor) == painted);
    CHECK(CountTriangles(lines, FillColor) == plain);

    // 금지된 다각형은 면을 따라 꺼진다.
    lines.Flush();
    options.polygons = false;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.IsEmpty());

    // 비싸도 지날 수 있는 area는 금지가 아니다.
    const NavMesh costly = PaintedFloor(NavAreaObstacle);
    REQUIRE(costly.IsValid());
    options.polygons = true;
    REQUIRE(DrawNavMesh(costly, options, NavRebuildingTiles{}, Center, lines));
    CHECK(!lines.IsEmpty() && CountTriangles(lines, ForbiddenColor) == 0);
}

TEST(NavDebugDraw_ForbiddenLinkIsBlack) {
    SystemAllocator allocator;
    for (const uint8 area : {NavAreaLowHeight, NavAreaObstacle}) {
        NavGeometry geometry;
        REQUIRE(AddFloor(geometry, 100.0, 200.0, 900.0, 900.0, 0.0) &&
                AddFloor(geometry, 100.0, -900.0, 900.0, -200.0, 200.0));
        NavOffMeshLink link;
        link.start = Vec3d(500.0, 800.0, 0.0);
        link.end = Vec3d(500.0, -300.0, 200.0);
        link.area = area;
        REQUIRE(geometry.AddLink(link));
        const NavMesh navMesh =
            BuildDefault(geometry, Bounds(-1000.0, -1000.0, -100.0, 1000.0, 1000.0, 400.0));
        REQUIRE(navMesh.IsValid());
        LineBatcher lines(allocator);
        NavDebugDrawOptions options;
        options.polygons = false;
        options.boundaries = false;
        options.forbidden = true;
        REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
        REQUIRE(!lines.Lines().IsEmpty());
        for (const BatchedLine& line : lines.Lines()) {
            CHECK((line.color == ForbiddenColor) == (area == NavAreaLowHeight));
        }
    }
}

// 정한 시간의 다섯 단계 색이고, 시간이 없는 tile은 area 색이다.
TEST(NavDebugDraw_BuildTimeSteps) {
    NavMesh navMesh = PaintedFloor(NavAreaDefault);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    const Array<NavTileCoord> tiles = AllTiles(allocator, navMesh);
    REQUIRE(tiles.Size() > StepCount + 1);
    NavMesh::State& state = *NavMeshInternal::MutableStateOf(navMesh);
    state.tileBuildNanoseconds.Clear();
    usize expected[StepCount] = {};
    for (usize i = 0; i < StepCount; ++i) {
        navigation::SetTileBuildTime(state, tiles[i], 100 + 25 * i);
        expected[i] = TriangleCountOf(navMesh, tiles[i]);
    }

    LineBatcher lines(allocator);
    NavDebugDrawOptions options = PolygonsOnly();
    options.buildTimes = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    const usize all = lines.Triangles().Size();
    usize timed = 0;
    for (usize i = 0; i < StepCount; ++i) {
        CHECK(expected[i] > 0 && CountTriangles(lines, StepColors[i]) == expected[i]);
        timed += expected[i];
    }

    CHECK(CountTriangles(lines, FillColor) == all - timed);

    // 면을 꺼도 시간이 있는 tile은 남는다.
    lines.Flush();
    options.polygons = false;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.Triangles().Size() == timed && CountTriangles(lines, FillColor) == 0);

    // 모두 같으면 첫 단계다.
    lines.Flush();
    state.tileBuildNanoseconds.Clear();
    navigation::SetTileBuildTime(state, tiles[0], 7);
    navigation::SetTileBuildTime(state, tiles[1], 7);
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(CountTriangles(lines, StepColors[0]) == expected[0] + expected[1]);
    CHECK(lines.Triangles().Size() == expected[0] + expected[1]);

    // 적은 시간이 하나도 없으면 그릴 것이 없다.
    lines.Flush();
    state.tileBuildNanoseconds.Clear();
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    CHECK(lines.IsEmpty());
}

TEST(NavDebugDraw_ColorOrder) {
    NavMesh navMesh = PaintedFloor(NavAreaLowHeight);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    const Array<NavTileCoord> tiles = AllTiles(allocator, navMesh);
    NavMesh::State& state = *NavMeshInternal::MutableStateOf(navMesh);
    state.tileBuildNanoseconds.Clear();
    for (const NavTileCoord tile : tiles) {
        navigation::SetTileBuildTime(state, tile, 100);
    }

    LineBatcher lines(allocator);
    NavDebugDrawOptions options = PolygonsOnly();
    options.buildTimes = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    const usize all = lines.Triangles().Size();
    CHECK(all > 0 && CountTriangles(lines, StepColors[0]) == all);

    // 금지가 지은 시간을 이긴다.
    lines.Flush();
    options.forbidden = true;
    REQUIRE(DrawNavMesh(navMesh, options, NavRebuildingTiles{}, Center, lines));
    const usize forbidden = CountTriangles(lines, ForbiddenColor);
    CHECK(forbidden > 0 && CountTriangles(lines, StepColors[0]) == all - forbidden);

    // 다시 짓는 tile이 모두를 이긴다. 가장 가까운 tile에는 칠한 자리가 있다.
    HashSet<uint64> queued(allocator);
    REQUIRE(queued.Add(navigation::TileKeyOf(tiles[0])));
    NavRebuildingTiles rebuilding;
    rebuilding.queued = &queued;
    const usize red = TriangleCountOf(navMesh, tiles[0]);
    lines.Flush();
    REQUIRE(DrawNavMesh(navMesh, options, rebuilding, Center, lines));
    CHECK(CountTriangles(lines, RebuildingColor) == red);
    CHECK(CountTriangles(lines, ForbiddenColor) < forbidden);
    CHECK(lines.Triangles().Size() == all);

    // 면을 꺼도 남는다.
    options = NavDebugDrawOptions();
    options.polygons = false;
    options.boundaries = false;
    lines.Flush();
    REQUIRE(DrawNavMesh(navMesh, options, rebuilding, Center, lines));
    CHECK(lines.Triangles().Size() == red && CountTriangles(lines, RebuildingColor) == red);
}

TEST(NavDebugDraw_RebuildingTilesUnion) {
    SystemAllocator allocator;
    const NavTileCoord waiting{1, -2};
    const NavTileCoord running{-3, 4};
    const NavTileCoord done{5, 6};
    NavRebuildingTiles tiles;
    CHECK(tiles.IsEmpty() && !tiles.Contains(waiting));

    HashSet<uint64> queued(allocator);
    HashSet<uint64> building(allocator);
    HashMap<uint64, double> rebuiltUntil(allocator);
    tiles.queued = &queued;
    tiles.building = &building;
    tiles.rebuiltUntil = &rebuiltUntil;
    CHECK(tiles.IsEmpty());

    REQUIRE(queued.Add(navigation::TileKeyOf(waiting)));
    REQUIRE(building.Add(navigation::TileKeyOf(running)));
    REQUIRE(rebuiltUntil.Insert(navigation::TileKeyOf(done), 2.0));
    tiles.now = 1.0;
    CHECK(!tiles.IsEmpty());
    CHECK(tiles.Contains(waiting) && tiles.Contains(running) && tiles.Contains(done));
    CHECK(!tiles.Contains(NavTileCoord{-2, 1}));
    // 끝 시각은 밖이다.
    tiles.now = 2.0;
    CHECK(!tiles.Contains(done) && tiles.Contains(waiting));
}

#if ROCKS_DEBUG_DRAWING
// 전체 빌드와 다시 짓기는 시간을 적고, 떼면 지운다.
TEST(NavDebugDraw_BuildTimesFollowTiles) {
    NavMesh navMesh = PaintedFloor(NavAreaDefault);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    const Array<NavTileCoord> tiles = AllTiles(allocator, navMesh);
    const NavMesh::State& state = *NavMeshInternal::StateOf(navMesh);
    CHECK(state.tileBuildNanoseconds.Count() == tiles.Size());
    for (const NavTileCoord tile : tiles) {
        const uint64* time = state.tileBuildNanoseconds.Find(navigation::TileKeyOf(tile));
        CHECK(time != nullptr && *time > 0);
    }

    const uint64 key = navigation::TileKeyOf(tiles[0]);
    Result<NavTileData> detached = NavMeshBuilder::TakeTile(navMesh, tiles[0]);
    REQUIRE(detached);
    CHECK(detached.Value().BuildNanoseconds() > 0 && !state.tileBuildNanoseconds.Contains(key));

    // 다시 붙이면 그 시간도 돌아온다.
    const uint64 time = detached.Value().BuildNanoseconds();
    NavTileData back[] = {Move(detached.Value())};
    CHECK(back[0].BuildNanoseconds() == time);
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, back));
    REQUIRE(state.tileBuildNanoseconds.Contains(key));
    CHECK(*state.tileBuildNanoseconds.Find(key) == time);

    REQUIRE(NavMeshBuilder::RemoveTile(navMesh, tiles[0]));
    CHECK(!state.tileBuildNanoseconds.Contains(key));

    NavGeometry floor;
    REQUIRE(AddFloor(floor, -WideHalf, -WideHalf, WideHalf, WideHalf, 0.0));
    Result<NavTileData> rebuilt = NavMeshBuilder::BuildTile(navMesh, tiles[0], floor);
    REQUIRE(rebuilt && !rebuilt.Value().IsEmpty());
    CHECK(rebuilt.Value().BuildNanoseconds() > 0);
    NavTileData fresh[] = {Move(rebuilt.Value())};
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, fresh));
    CHECK(state.tileBuildNanoseconds.Contains(key));

    // 빈 tile을 붙이면 자리도 시간도 없어진다.
    Result<NavTileData> empty = NavMeshBuilder::BuildTile(navMesh, tiles[0], NavGeometry());
    REQUIRE(empty && empty.Value().IsEmpty());
    NavTileData nothing[] = {Move(empty.Value())};
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, nothing));
    CHECK(!state.tileBuildNanoseconds.Contains(key));
}

namespace {

bool Run(AttachFixture& fixture, StringView line) noexcept {
    rocks::config::ConfigContext& context = fixture.settings.Context();
    return context.ExecuteConsoleLine(line, nullptr) && context.Sync();
}

const LineBatcher& DrawnFrom(AttachFixture& fixture, const Vec3d& location) noexcept {
    LineBatchSubsystem& lines = *fixture.world->GetSubsystem<LineBatchSubsystem>();
    const DebugDrawView view{location};
    lines.DrawSources(&view);
    return lines.SourceBatcher();
}

const LineBatcher& Drawn(AttachFixture& fixture) noexcept {
    return DrawnFrom(fixture, Center);
}

usize RedTriangles(AttachFixture& fixture) noexcept {
    return CountTriangles(Drawn(fixture), RebuildingColor);
}

// navmesh의 칸을 모두 끄고 표시를 켠다.
bool DrawOnlyInputs(AttachFixture& fixture) noexcept {
    return Run(fixture, "navigation.draw true") && Run(fixture, "navigation.draw_polygons false") &&
           Run(fixture, "navigation.draw_boundaries false") &&
           Run(fixture, "navigation.draw_rebuilding false");
}

const Vec3d SmallBox(100.0, 100.0, 100.0);

} // namespace

TEST(NavDebugDraw_RebuiltTilesStayRedForAWhile) {
    AttachFixture fixture(DebugDrawWorld{.layer = StringView(DynamicLayer)});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay() &&
            fixture.Tick());
    REQUIRE(Run(fixture, "navigation.draw true"));
    // 전체 빌드는 붉게 두지 않는다.
    CHECK(RedTriangles(fixture) == 0);

    const uint64 rebuilt = fixture.Navigation().TileRebuildCount();
    REQUIRE(fixture.AddBox(Center, SmallBox) && fixture.Tick());
    REQUIRE(fixture.Navigation().TileRebuildCount() > rebuilt);
    const usize red = RedTriangles(fixture);
    CHECK(red > 0 && red < Drawn(fixture).Triangles().Size());
    REQUIRE(fixture.Tick());
    CHECK(RedTriangles(fixture) == red);
    REQUIRE(Run(fixture, "navigation.draw_rebuilding false"));
    CHECK(RedTriangles(fixture) == 0);
    REQUIRE(Run(fixture, "navigation.draw_rebuilding true"));

    for (usize i = 0; i < TicksPastHighlight; ++i) {
        REQUIRE(fixture.Tick());
    }

    CHECK(RedTriangles(fixture) == 0 && !Drawn(fixture).Triangles().IsEmpty());

    // 시간이 0이면 붙자마자 제 색이다.
    REQUIRE(Run(fixture, "navigation.draw_rebuilt_time_ms 0"));
    REQUIRE(fixture.AddBox(Vec3d(1000.0, 0.0, 0.0), SmallBox) && fixture.Tick());
    CHECK(RedTriangles(fixture) == 0);

    // 표시가 꺼져 있을 때 붙은 tile은 적지 않는다.
    REQUIRE(Run(fixture, "navigation.draw_rebuilt_time_ms 200"));
    REQUIRE(Run(fixture, "navigation.draw false"));
    REQUIRE(fixture.AddBox(Vec3d(-1000.0, 0.0, 0.0), SmallBox) && fixture.Tick());
    REQUIRE(Run(fixture, "navigation.draw true"));
    CHECK(RedTriangles(fixture) == 0);
}

TEST(NavDebugDraw_FullRebuildClearsRedTiles) {
    AttachFixture fixture(DebugDrawWorld{.layer = StringView(DynamicLayer)});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay() &&
            fixture.Tick());
    REQUIRE(Run(fixture, "navigation.draw true"));
    REQUIRE(fixture.AddBox(Center, SmallBox) && fixture.Tick());
    REQUIRE(RedTriangles(fixture) > 0);
    REQUIRE(fixture.Navigation().Rebuild());
    CHECK(RedTriangles(fixture) == 0);
}

// 기다리는 tile과 worker가 짓고 있는 tile도 붉다.
TEST(NavDebugDraw_WaitingAndRunningTilesAreRed) {
    TileWorkers workers(1);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    AttachFixture fixture(
        DebugDrawWorld{.layer = StringView(R"({ "Navigation": { "runtimeGeneration": "Dynamic",
                                                 "maxSimultaneousTileJobs": 1 } })"),
                       .scheduler = &workers.scheduler});
    GateOpener opener(gate);
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    REQUIRE(Run(fixture, "navigation.draw true"));
    REQUIRE(Run(fixture, "navigation.draw_rebuilt_time_ms 0"));
    REQUIRE(RedTriangles(fixture) == 0);

    // 한 변이 tile보다 길어 tile 여럿에 닿는다.
    REQUIRE(fixture.AddBox(Center, Vec3d(600.0, 600.0, 100.0)) && fixture.Tick());
    REQUIRE(fixture.Navigation().RunningTileJobCount() == 1 && gate.WaitEntered());
    const usize pending = fixture.Navigation().PendingTileCount();
    REQUIRE(pending > 0);
    // 옛 navmesh의 tile 넷 이상이 붉다. 평평한 바닥이라 tile마다 삼각형이 둘 이상이다.
    CHECK(RedTriangles(fixture) >= 2 * (1 + pending));
    CHECK(RedTriangles(fixture) < Drawn(fixture).Triangles().Size());
}

// 모은 형상은 요소가 바뀌면 다음 그리기에 반영된다.
TEST(NavDebugDraw_GeometryFollowsElements) {
    AttachFixture fixture(DebugDrawWorld{.layer = StringView(DynamicLayer)});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay() &&
            fixture.Tick());
    REQUIRE(DrawOnlyInputs(fixture));
    CHECK(Drawn(fixture).IsEmpty());
    REQUIRE(Run(fixture, "navigation.draw_geometry true"));
    REQUIRE(Drawn(fixture).Triangles().Size() == BoxTriangles);
    CHECK(Drawn(fixture).Lines().IsEmpty());
    CHECK(CountTriangles(Drawn(fixture), GeometryColor) == BoxTriangles);
    // 올리지 않은 제자리다.
    for (const BatchedTriangle& triangle : Drawn(fixture).Triangles()) {
        CHECK(triangle.depthGroup == DebugDepthGroup::World);
        CHECK(triangle.a.z == 0.0 || triangle.a.z == -2.0 * SlabHalfZ);
        CHECK(math::Abs(triangle.a.x) == WideFloorHalf && math::Abs(triangle.a.y) == WideFloorHalf);
    }

    SpawnParams params;
    auto actor = fixture.world->SpawnActor<Actor>(params);
    REQUIRE(actor);
    auto box = fixture.world->AddComponent<BoxComponent>(actor.Value());
    REQUIRE(box);
    const auto place = [&](const Vec3d& location) noexcept {
        auto placed =
            fixture.world->With<BoxComponent>(box.Value(), [&](BoxComponent& component) noexcept {
                return component.SetRelativeLocation(location).IsOk() &&
                       component.SetBoxExtent(SmallBox).IsOk();
            });
        return placed && placed.Value() && fixture.Tick();
    };
    const auto farthestX = [&]() noexcept {
        double x = 0.0;
        for (const BatchedTriangle& triangle : Drawn(fixture).Triangles()) {
            if (triangle.a.z > 0.0) {
                x = math::Max(x, triangle.a.x);
            }
        }

        return x;
    };
    REQUIRE(place(Vec3d(500.0, 0.0, 0.0)));
    CHECK(Drawn(fixture).Triangles().Size() == BoxTriangles * 2 && farthestX() == 600.0);
    REQUIRE(place(Vec3d(1500.0, 0.0, 0.0)));
    CHECK(Drawn(fixture).Triangles().Size() == BoxTriangles * 2 && farthestX() == 1600.0);
    REQUIRE(fixture.world->DestroyActor(actor.Value()) && fixture.TickAfterDestroy());
    CHECK(Drawn(fixture).Triangles().Size() == BoxTriangles);

    // 면 거리 안에 닿는 삼각형만 남는다. 바닥의 윗면과 아랫면은 view를 덮는다.
    REQUIRE(Run(fixture, "navigation.draw_fill_distance 1000"));
    CHECK(Drawn(fixture).Triangles().Size() == 4);
    CHECK(DrawnFrom(fixture, Vec3d(WideFloorHalf + 5000.0, 0.0, 0.0)).IsEmpty());
    REQUIRE(Run(fixture, "navigation.draw_fill_distance 0"));
    CHECK(DrawnFrom(fixture, Vec3d(1.0e6, 0.0, 0.0)).Triangles().Size() == BoxTriangles);
}

// DynamicModifiersOnly는 다시 지을 때 쓰는 표면의 바닥을 보이고, 실행 중 갱신이 없는 World에는 그릴
// 것이 없다.
TEST(NavDebugDraw_GeometryOfOtherGenerations) {
    AttachFixture stored(DebugDrawWorld{.layer = StringView(ModifiersOnlyLayer)});
    REQUIRE(stored.ready && stored.AddWideFloor() && stored.world->BeginPlay() && stored.Tick());
    REQUIRE(DrawOnlyInputs(stored) && Run(stored, "navigation.draw_geometry true"));
    const usize ground = Drawn(stored).Triangles().Size();
    CHECK(ground > 0);
    // 걸을 수 있는 윗면만 나온다. 가장자리는 agent 반경만큼 좁다.
    for (const BatchedTriangle& triangle : Drawn(stored).Triangles()) {
        for (const Vec3d& vertex : {triangle.a, triangle.b, triangle.c}) {
            CHECK(math::Abs(vertex.z) < 2.0 * SlabHalfZ);
            CHECK(math::Abs(vertex.x) < WideFloorHalf && math::Abs(vertex.y) < WideFloorHalf);
        }
    }

    // modifier는 표면을 바꾸지 않는다.
    REQUIRE(!stored.AddHole(Center).IsNull() && stored.Tick() && stored.Tick());
    CHECK(Drawn(stored).Triangles().Size() == ground);
    REQUIRE(Run(stored, "navigation.draw_geometry false") &&
            Run(stored, "navigation.draw_elements true"));
    // 경계 volume과 구멍이다. 바닥은 따라가지 않는다.
    CHECK(Drawn(stored).Lines().Size() == BoxLines * 2);

    AttachFixture fixedMesh(DebugDrawWorld{
        .layer = StringView(R"({ "Navigation": { "runtimeGeneration": "Static" } })")});
    REQUIRE(fixedMesh.ready && fixedMesh.AddWideFloor() && fixedMesh.world->BeginPlay());
    REQUIRE(DrawOnlyInputs(fixedMesh) && Run(fixedMesh, "navigation.draw_geometry true") &&
            Run(fixedMesh, "navigation.draw_elements true"));
    CHECK(Drawn(fixedMesh).IsEmpty());
}

TEST(NavDebugDraw_ElementBoxes) {
    AttachFixture fixture(DebugDrawWorld{.layer = StringView(DynamicLayer)});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay() &&
            fixture.Tick());
    REQUIRE(DrawOnlyInputs(fixture) && Run(fixture, "navigation.draw_elements true"));
    const usize before = Drawn(fixture).Lines().Size();
    // 바닥과 경계 볼륨이다.
    CHECK(before == BoxLines * 2);
    CHECK(Drawn(fixture).Triangles().IsEmpty());
    for (const BatchedLine& line : Drawn(fixture).Lines()) {
        CHECK(line.color == ElementColor && line.thickness == 0.0f &&
              line.depthGroup == DebugDepthGroup::World);
    }

    REQUIRE(fixture.AddBox(Center, SmallBox) && fixture.Tick());
    CHECK(Drawn(fixture).Lines().Size() == before + BoxLines);
    CHECK(DrawnFrom(fixture, Vec3d(1.0e6, 0.0, 0.0)).IsEmpty());
}
#endif

// 요소 상자는 상자까지의 수평 거리로 거른다.
TEST(NavDebugDraw_ElementDistance) {
    navigation::NavElementIndex index;
    SystemAllocator allocator;
    LineBatcher lines(allocator);
    NavDebugDrawOptions options;
    options.distance = 1000.0;
    // 꺼진 색인이다.
    CHECK(navigation::DrawNavElements(index, options, Center, lines) && lines.IsEmpty());
    REQUIRE(index.Activate());

    const auto add = [&](uint32 slot, const Box<double>& bounds) noexcept {
        navigation::NavIndexedElement element;
        element.bounds = bounds;
        element.kind = navigation::NavElementKind::Geometry;
        return index.Set(ObjectHandle{1u, slot, 1u}, element).IsOk();
    };
    // 거리에 닿는 상자, 높은 상자, 네모난 범위의 모서리에만 드는 상자, 먼 상자다.
    REQUIRE(add(1, Bounds(1000.0, -10.0, -10.0, 1100.0, 10.0, 10.0)));
    REQUIRE(add(2, Bounds(-10.0, -10.0, 90000.0, 10.0, 10.0, 90010.0)));
    REQUIRE(add(3, Bounds(900.0, 900.0, -10.0, 1100.0, 1100.0, 10.0)));
    REQUIRE(add(4, Bounds(5000.0, 0.0, 0.0, 5100.0, 10.0, 10.0)));
    REQUIRE(navigation::DrawNavElements(index, options, Center, lines));
    REQUIRE(lines.Lines().Size() == BoxLines * 2);
    double lowestX = 0.0;
    double highestX = 0.0;
    for (const BatchedLine& line : lines.Lines()) {
        lowestX = math::Min(lowestX, math::Min(line.start.x, line.end.x));
        highestX = math::Max(highestX, math::Max(line.start.x, line.end.x));
    }

    CHECK(lowestX == -10.0 && highestX == 1100.0);

    lines.Flush();
    options.distance = 0.0;
    CHECK(navigation::DrawNavElements(index, options, Center, lines) && lines.IsEmpty());
}

// heightfield는 view 둘레의 칸만 그리고 구멍 칸을 뺀다.
TEST(NavDebugDraw_GeometryDrawsHeightfields) {
    constexpr double Spacing = nav_heightfield::SampleSpacing;
    constexpr double Middle = nav_heightfield::FieldLength * 0.5;
    constexpr usize Cells = (nav_heightfield::SampleCount - 1) * (nav_heightfield::SampleCount - 1);
    constexpr usize HoleCells = 8 * 8;
    const Vec3d offset(3000.0, -2000.0, 50.0);
    navigation::NavDebugCollection collection;
    REQUIRE(collection.geometry.AddHeightfield(nav_heightfield::MakeHills(), Transform::Identity(),
                                               Transform(Quatd(), offset, Vec3d(1.0, 1.0, 1.0))));
    collection.valid = true;

    SystemAllocator allocator;
    LineBatcher lines(allocator);
    navigation::DrawDebugCollection(collection, Center, lines);
    CHECK(lines.Triangles().Size() == (Cells - HoleCells) * 2);
    CHECK(CountTriangles(lines, GeometryColor) == (Cells - HoleCells) * 2);

    // 거리가 있으면 둘레의 칸만이다. 구멍 한가운데에서는 구멍의 변까지 닿지 않으면 없다.
    lines.Flush();
    collection.fillDistance = 2.4 * Spacing;
    navigation::DrawDebugCollection(collection, offset + Vec3d(Middle, Middle, 0.0), lines);
    CHECK(lines.IsEmpty());
    const Vec3d corner = offset + Vec3d(10.5 * Spacing, 10.5 * Spacing, 1.0e6);
    navigation::DrawDebugCollection(collection, corner, lines);
    // 두 칸 떨어진 칸까지 1.5칸, 세 칸 떨어진 칸까지 2.5칸이다.
    CHECK(lines.Triangles().Size() == 5 * 5 * 2);
    for (const BatchedTriangle& triangle : lines.Triangles()) {
        CHECK(math::Abs(triangle.a.x - corner.x) <= 2.5 * Spacing);
        CHECK(math::Abs(triangle.a.y - corner.y) <= 2.5 * Spacing);
        CHECK(triangle.a.z >= offset.z && triangle.a.z <= offset.z + 125.0);
    }

    // 지형 밖이면 없다.
    lines.Flush();
    navigation::DrawDebugCollection(collection, offset - Vec3d(5000.0, 0.0, 0.0), lines);
    CHECK(lines.IsEmpty());
}

// 인스턴스 표면은 상자가 면 거리 안에 드는 인스턴스만 그린다.
TEST(NavDebugDraw_GeometryDrawsInstances) {
    SystemAllocator allocator;
    Array<Vec3d> vertices(allocator);
    Array<uint32> indices(allocator);
    Array<Transform> instances(allocator);
    const Vec3d corners[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 0.0, 0.0), Vec3d(0.0, 100.0, 0.0)};
    const uint32 numbers[] = {0, 1, 2};
    const Vec3d offset(3000.0, -2000.0, 50.0);
    REQUIRE(vertices.TryAppend(Span<const Vec3d>(corners)));
    REQUIRE(indices.TryAppend(Span<const uint32>(numbers)));
    REQUIRE(instances.TryPushBack(Transform::Identity()));
    REQUIRE(instances.TryPushBack(Transform(Quatd::Identity(), offset, Vec3d(2.0, 2.0, 2.0))));
    auto surface = NavInstancedSurface::Create(Move(vertices), Move(indices), Move(instances));
    REQUIRE(surface);
    navigation::NavDebugCollection collection;
    REQUIRE(collection.geometry.AddInstancedSurface(surface.Value()));
    collection.valid = true;

    LineBatcher lines(allocator);
    navigation::DrawDebugCollection(collection, Center, lines);
    CHECK(CountTriangles(lines, GeometryColor) == 2u);

    lines.Flush();
    collection.fillDistance = 500.0;
    navigation::DrawDebugCollection(collection, offset, lines);
    REQUIRE(lines.Triangles().Size() == 1u);
    CHECK(lines.Triangles()[0].b == offset + Vec3d(200.0, 0.0, 0.0));
    lines.Flush();
    navigation::DrawDebugCollection(collection, offset * 0.5, lines);
    CHECK(lines.IsEmpty());
}

// 색인이 그대로이고 view가 여유 안이면 다시 모으지 않는다.
TEST(NavDebugDraw_CollectionIsReused) {
    AttachFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.ready && fixture.AddWideFloor());
    SystemAllocator allocator;
    Array<ObjectHandle> components(allocator);
    REQUIRE(CollectNavComponentHandles(*fixture.world, components) && !components.IsEmpty());
    navigation::NavDynamicState state;
    navigation::NavIndexedElement element;
    element.bounds =
        Bounds(-WideFloorHalf, -WideFloorHalf, -2.0 * SlabHalfZ, WideFloorHalf, WideFloorHalf, 0.0);
    element.kind = navigation::NavElementKind::Geometry;

    const PhysicsSettings physics;
    const NavAreaTable areas;
    NavCollectWarnings warnings;
    navigation::NavDebugCollection collection;
    double distance = 1000.0;
    const auto update = [&](const Vec3d& viewer) noexcept {
        return navigation::UpdateDebugCollection(*fixture.world, physics, areas, state, distance,
                                                 viewer, warnings, collection);
    };
    const auto collects = [&](const Vec3d& viewer) noexcept {
        Result<bool> updated = update(viewer);
        CHECK(updated);
        return updated && updated.Value();
    };
    // 색인이 꺼져 있으면 모으지 않는다.
    CHECK(!collects(Center) && !collection.valid);

    REQUIRE(state.index.Activate());
    CHECK(collects(Center) && collection.valid && collection.geometry.indices.IsEmpty());
    for (const ObjectHandle component : components) {
        REQUIRE(state.index.Set(component, element));
    }

    CHECK(collects(Center) && collection.geometry.TriangleCount() == BoxTriangles);
    CHECK(!collects(Center));
    // 여유는 면 거리의 1/4이다.
    CHECK(!collects(Vec3d(250.0, 0.0, 9000.0)));
    CHECK(collects(Vec3d(250.5, 0.0, 0.0)));
    CHECK(!collects(Vec3d(250.5, 0.0, 0.0)));
    distance = 2000.0;
    CHECK(collects(Vec3d(250.5, 0.0, 0.0)));
    // 0이면 어디서 보아도 모두다.
    distance = 0.0;
    CHECK(collects(Center) && !collects(Vec3d(1.0e7, 0.0, 0.0)));
    CHECK(collection.geometry.TriangleCount() == BoxTriangles);
    CHECK(state.index.Remove(components[0]) && collects(Center));
    state.index.Deactivate();
    CHECK(!collects(Center) && !collection.valid && collection.geometry.indices.IsEmpty());
}

} // namespace rocks::test::nav_debug_draw_inputs_tests_file
