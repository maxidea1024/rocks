// navigation 디버그 글자 시험이다(Docs/Design/Navigation 9.7·9.9절 NV8c): 다각형과 tile의 글자,
// 거리와 상한, 화면 요약, CVar와 agent 고르기, 스트리밍 셀, 글자 목록이 없는 World.
#include "../Private/NavDebugDrawOptions.h"
#include "../Private/NavDebugInformation.h"
#include "../Private/NavDebugLabelOptions.h"
#include "../Private/NavDebugLabels.h"
#include "../Private/NavMeshState.h"
#include "NavLevelAttachFixture.h"
#include "NavStreamedLevelFixture.h"
#include "NavTestGeometry.h"
#include "NavTileJobGate.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Navigation/NavDebugGeometry.h>
#include <Navigation/NavDebugGeometryOptions.h>
#include <Navigation/NavMesh.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>

namespace rocks::test::nav_debug_labels_tests_file {

using namespace nav_streamed_level_fixture;
using nav_test_geometry::AddFloor;
using nav_test_geometry::AreaNames;
using nav_test_geometry::BuildDefault;
using nav_test_geometry::BuildIn;
using nav_tile_job_gate::GateOpener;
using nav_tile_job_gate::TestGate;
using nav_tile_job_gate::TileJobHooksScope;
using nav_tile_job_gate::TileWorkers;
using navigation::AddNavMeshInformation;
using navigation::AddNavMeshLabels;
using navigation::NavDebugDrawOptions;
using navigation::NavDebugInformation;
using navigation::NavDebugLabelOptions;

namespace {

// 바닥 반 크기(cm)다. tile이 서른여섯이다.
constexpr double WideHalf = 2900.0;
constexpr double PaintHalf = 300.0;
// 기본 올리는 높이 10에 agent 반경 34의 1/10을 더한 값(cm)이다.
constexpr double DefaultLift = 13.4;
constexpr double PositionTolerance = 1.0e-4;
constexpr double HeightTolerance = 15.0;
constexpr usize TextBytes = 256;
constexpr uint64 Millisecond = 1000000;

const Vec3d Center(0.0, 0.0, 0.0);

// 가운데를 paint area로 칠한 바닥이다.
NavMesh PaintedFloor(uint8 paint, const NavAreaTable& areas) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -WideHalf, -WideHalf, WideHalf, WideHalf, 0.0);
    (void)geometry.AddBoxModifier(
        Bounds(-PaintHalf, -PaintHalf, -100.0, PaintHalf, PaintHalf, 100.0), Transform(), paint);
    Result<NavMesh> built =
        BuildIn(geometry, Bounds(-WideHalf, -WideHalf, -200.0, WideHalf, WideHalf, 600.0),
                NavAgentSettings{}, NavMeshGenerationSettings{}, areas);
    return built ? Move(built.Value()) : NavMesh();
}

NavMesh PaintedFloor(uint8 paint) noexcept {
    return PaintedFloor(paint, NavAreaTable());
}

// 글자와 같은 차례(가까운 tile부터)로 다각형을 꺼낸다.
bool ExtractPolygons(const NavMesh& navMesh, const Vec3d& viewer, NavDebugGeometry& out) noexcept {
    SystemAllocator allocator;
    Array<NavTileCoord> tiles(allocator);
    if (!navMesh.AppendTileCoordsNear(viewer, 0.0, tiles)) {
        return false;
    }

    NavDebugGeometryOptions options;
    options.triangles = false;
    options.polyEdges = false;
    options.boundaryEdges = false;
    options.links = false;
    for (const NavTileCoord tile : tiles) {
        if (!navMesh.AppendDebugGeometry(tile, options, out)) {
            return false;
        }
    }

    return true;
}

template <class... Args>
bool Says(StringView text, StringView format, const Args&... args) noexcept {
    char buffer[TextBytes];
    FixedStringBuilder expected(buffer);
    expected.AppendFormat(format, args...);
    return text == expected.View();
}

// 줄의 글이다. navigation의 줄은 조각이 하나이고, 빈 줄에는 조각이 없다.
StringView LineText(const DebugTextBatch& batch, const DebugTextLine& line) noexcept {
    const Span<const DebugTextRun> runs = batch.RunsOf(line);
    return runs.IsEmpty() ? StringView() : batch.TextOf(runs[0]);
}

bool HasLine(const DebugTextBatch& batch, StringView line) noexcept {
    for (const DebugTextLine& candidate : batch.Lines()) {
        if (LineText(batch, candidate) == line) {
            return true;
        }
    }

    return false;
}

// 이 글로 시작하는 줄의 수다.
usize CountLinesFrom(const DebugTextBatch& batch, StringView beginning) noexcept {
    usize count = 0;
    for (const DebugTextLine& line : batch.Lines()) {
        count += LineText(batch, line).StartsWith(beginning) ? 1u : 0u;
    }

    return count;
}

// 줄이 이 차례 그대로인가다.
template <usize Count>
bool ReadsLines(const DebugTextBatch& batch, const StringView (&expected)[Count]) noexcept {
    if (batch.Lines().Size() != Count) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        if (LineText(batch, batch.Lines()[index]) != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 넷을 하나씩 켜면 그 줄만, 함께 켜면 정한 차례의 네 줄이다.
TEST(NavDebugLabels_PolygonText) {
    NavMesh navMesh = PaintedFloor(NavAreaObstacle);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    REQUIRE(ExtractPolygons(navMesh, Center, geometry) && !geometry.polygons.IsEmpty());
    DebugTextBatch texts(allocator);
    REQUIRE(AddNavMeshLabels(navMesh, NavDebugLabelOptions{}, NavDebugDrawOptions{}, nullptr,
                             Center, texts));
    CHECK(texts.IsEmpty());

    usize painted = 0;
    for (uint32 part = 0; part < 5; ++part) {
        const bool all = part == 4;
        NavDebugLabelOptions labels;
        labels.polygonIndices = all || part == 0;
        labels.polygonCosts = all || part == 1;
        labels.polygonFlags = all || part == 2;
        labels.polygonAreas = all || part == 3;
        texts.Clear();
        REQUIRE(AddNavMeshLabels(navMesh, labels, NavDebugDrawOptions{}, nullptr, Center, texts));
        REQUIRE(texts.Labels().Size() == geometry.polygons.Size());
        for (usize i = 0; i < geometry.polygons.Size(); ++i) {
            const NavDebugPolygon& polygon = geometry.polygons[i];
            const DebugTextLabel& label = texts.Labels()[i];
            CHECK((label.location - polygon.center - Vec3d(0.0, 0.0, DefaultLift)).Length() <=
                  PositionTolerance);
            CHECK(label.color == Color::White());
            const bool obstacle = polygon.area == NavAreaObstacle;
            const StringView cost = obstacle ? "Cost Default/Fixed: [1000000.000 : 0.000]"
                                             : "Cost Default/Fixed: [1.000 : 0.000]";
            const StringView area = obstacle ? "AreaID: 1" : "AreaID: 63";
            const StringView text = texts.TextOf(label);
            switch (part) {
            case 0:
                CHECK(Says(text, "Index Tile/Poly: [{} : {}]", polygon.tile, polygon.index));
                break;
            case 1:
                CHECK(text == cost);
                break;
            case 2:
                CHECK(text == "Flags Poly/Area: [0x1 : 0x1]");
                break;
            case 3:
                CHECK(text == area);
                painted += obstacle ? 1u : 0u;
                break;
            default:
                CHECK(Says(text, "Index Tile/Poly: [{} : {}]\n{}\nFlags Poly/Area: [0x1 : 0x1]\n{}",
                           polygon.tile, polygon.index, cost, area));
                break;
            }
        }

        // 이름을 읽을 pool이 없으면 번호만 낸다.
        if (labels.polygonAreas) {
            CHECK(ReadsLines(texts, {"Areas:", "  1", "  63", ""}));
        } else {
            CHECK(texts.Lines().IsEmpty());
        }
    }

    CHECK(painted > 0 && painted < geometry.polygons.Size());
}

// 다각형에 적힌 flag와 area의 flag를 함께 보인다. 비용이 가장 큰 값이어도 줄이 잘리지 않는다.
TEST(NavDebugLabels_ImpassablePolygonText) {
    NavMesh navMesh = PaintedFloor(NavAreaLowHeight);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    DebugTextBatch texts(allocator);
    NavDebugLabelOptions labels;
    labels.polygonIndices = true;
    labels.polygonCosts = true;
    labels.polygonFlags = true;
    labels.polygonAreas = true;
    REQUIRE(AddNavMeshLabels(navMesh, labels, NavDebugDrawOptions{}, nullptr, Center, texts));
    usize blocked = 0;
    for (const DebugTextLabel& label : texts.Labels()) {
        const StringView text = texts.TextOf(label);
        const bool impassable = text.EndsWith("\nFlags Poly/Area: [0x0 : 0x0]\nAreaID: 62");
        CHECK(impassable || text.EndsWith("\nFlags Poly/Area: [0x1 : 0x1]\nAreaID: 63"));
        CHECK(text.StartsWith("Index Tile/Poly: ["));
        blocked += impassable ? 1u : 0u;
    }

    CHECK(blocked > 0 && blocked < texts.Labels().Size());
}

// 화면 줄에는 글자를 붙인 area만 번호 차례로 이름과 함께 나온다.
TEST(NavDebugLabels_AreaLinesAreNamed) {
    AreaNames names;
    const NavAreaDefinition mud = names.Area("Mud", 3.0f, 7.5f);
    REQUIRE(names.ready);
    Result<NavAreaTable> table =
        NavAreaTable::Create(&names.pool, Span<const NavAreaDefinition>(&mud, 1));
    REQUIRE(table);
    NavMesh navMesh = PaintedFloor(NavFirstProjectArea, table.Value());
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    DebugTextBatch texts(allocator);
    NavDebugLabelOptions labels;
    labels.polygonAreas = true;
    labels.polygonCosts = true;
    NavDebugDrawOptions drawing;
    REQUIRE(AddNavMeshLabels(navMesh, labels, drawing, &names.pool, Center, texts));
    CHECK(ReadsLines(texts, {"Areas:", "  2: Mud", "  63: Default", ""}));
    usize muddy = 0;
    for (const DebugTextLabel& label : texts.Labels()) {
        muddy += texts.TextOf(label) == "Cost Default/Fixed: [3.000 : 7.500]\nAreaID: 2" ? 1u : 0u;
    }

    CHECK(muddy > 0);

    // 칠한 자리가 거리 밖이면 그 area의 줄도 없다.
    texts.Clear();
    drawing.distance = 1500.0;
    REQUIRE(AddNavMeshLabels(navMesh, labels, drawing, &names.pool, Vec3d(WideHalf, WideHalf, 0.0),
                             texts));
    CHECK(!texts.Labels().IsEmpty() && ReadsLines(texts, {"Areas:", "  63: Default", ""}));

    // 글자가 하나도 없으면 제목도 없다.
    texts.Clear();
    REQUIRE(AddNavMeshLabels(navMesh, labels, drawing, &names.pool, Vec3d(1.0e6, 0.0, 0.0), texts));
    CHECK(texts.IsEmpty());
}

// 링크 다각형에는 글자가 없다.
TEST(NavDebugLabels_LinksHaveNoPolygonText) {
    NavGeometry input;
    REQUIRE(AddFloor(input, 100.0, 100.0, 900.0, 900.0, 0.0));
    const Box<double> bounds = Bounds(0.0, 0.0, -200.0, 988.0, 988.0, 600.0);
    NavMesh plain = BuildDefault(input, bounds);
    NavOffMeshLink link;
    link.start = Vec3d(300.0, 500.0, 0.0);
    link.end = Vec3d(700.0, 500.0, 0.0);
    REQUIRE(input.AddLink(link));
    NavMesh linked = BuildDefault(input, bounds);
    REQUIRE(plain.IsValid() && linked.IsValid());
    SystemAllocator allocator;
    DebugTextBatch before(allocator);
    DebugTextBatch after(allocator);
    NavDebugLabelOptions labels;
    labels.polygonIndices = true;
    REQUIRE(AddNavMeshLabels(plain, labels, NavDebugDrawOptions{}, nullptr, Center, before));
    REQUIRE(AddNavMeshLabels(linked, labels, NavDebugDrawOptions{}, nullptr, Center, after));
    CHECK(!before.Labels().IsEmpty() && before.Labels().Size() == after.Labels().Size());
}

// tile 글자는 tile마다 하나이고, 가운데 아래의 면 위에 선다.
TEST(NavDebugLabels_TileText) {
    NavMesh navMesh = PaintedFloor(NavAreaDefault);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    Array<NavTileCoord> tiles(allocator);
    REQUIRE(navMesh.AppendTileCoordsNear(Center, 0.0, tiles));
    REQUIRE(tiles.Size() > 3);
    NavMesh::State& state = *NavMeshInternal::MutableStateOf(navMesh);
    state.tileBuildNanoseconds.Clear();
    navigation::SetTileBuildTime(state, tiles[1], Millisecond + Millisecond / 4);
    navigation::SetTileBuildTime(state, tiles[2], Millisecond / 1000);

    DebugTextBatch texts(allocator);
    NavDebugLabelOptions labels;
    labels.tiles = true;
    REQUIRE(AddNavMeshLabels(navMesh, labels, NavDebugDrawOptions{}, nullptr, Center, texts));
    REQUIRE(texts.Labels().Size() == tiles.Size() && texts.Lines().IsEmpty());
    for (usize i = 0; i < tiles.Size(); ++i) {
        const DebugTextLabel& label = texts.Labels()[i];
        CHECK(Says(texts.TextOf(label), "({},{})", tiles[i].x, tiles[i].y));
        // tile 안이고, 상자의 윗면이 아니라 바닥에서 올린 높이다.
        CHECK(TileAt(navMesh, label.location, DefaultTileWidth) == tiles[i]);
        CHECK(math::Abs(label.location.z - DefaultLift) <= HeightTolerance);
    }

    // 지은 시간은 그 아래 줄이고, 시간이 없는 tile에는 없다.
    texts.Clear();
    labels.buildTimes = true;
    REQUIRE(AddNavMeshLabels(navMesh, labels, NavDebugDrawOptions{}, nullptr, Center, texts));
    REQUIRE(texts.Labels().Size() == tiles.Size());
    CHECK(Says(texts.TextOf(texts.Labels()[0]), "({},{})", tiles[0].x, tiles[0].y));
    CHECK(Says(texts.TextOf(texts.Labels()[1]), "({},{})\n1.25 ms", tiles[1].x, tiles[1].y));

    // 시간만 켜면 시간이 있는 tile에만 붙는다. 아주 짧아도 0으로 나온다.
    texts.Clear();
    labels.tiles = false;
    REQUIRE(AddNavMeshLabels(navMesh, labels, NavDebugDrawOptions{}, nullptr, Center, texts));
    REQUIRE(texts.Labels().Size() == 2);
    CHECK(texts.TextOf(texts.Labels()[0]) == "1.25 ms");
    CHECK(texts.TextOf(texts.Labels()[1]) == "0.00 ms");
}

// 가운데 아래에 면이 없으면 가까운 면, 설 수 있는 면이 없으면 상자의 윗면 가운데다.
TEST(NavDebugLabels_TileTextWithoutFloorBelow) {
    SystemAllocator allocator;
    NavDebugLabelOptions labels;
    labels.tiles = true;
    const Box<double> bounds = Bounds(0.0, 0.0, -200.0, 988.0, 988.0, 600.0);
    NavGeometry corner;
    REQUIRE(AddFloor(corner, 0.0, 0.0, 400.0, 400.0, 0.0));
    NavMesh beside = BuildDefault(corner, bounds);
    REQUIRE(beside.TileCount() == 1);
    DebugTextBatch texts(allocator);
    REQUIRE(AddNavMeshLabels(beside, labels, NavDebugDrawOptions{}, nullptr, Center, texts));
    REQUIRE(texts.Labels().Size() == 1);
    const Vec3d nearest = texts.Labels()[0].location;
    CHECK(nearest.x > 300.0 && nearest.x < 400.0 && nearest.y > 300.0 && nearest.y < 400.0);
    CHECK(math::Abs(nearest.z - DefaultLift) <= HeightTolerance);

    // 모두 지나지 못하는 area다. 기본 filter로는 투영할 곳이 없다.
    NavGeometry closed;
    REQUIRE(AddFloor(closed, 0.0, 0.0, 988.0, 988.0, 0.0));
    REQUIRE(closed.AddBoxModifier(Bounds(-100.0, -100.0, -100.0, 1100.0, 1100.0, 100.0),
                                  Transform(), NavAreaLowHeight));
    NavMesh blocked = BuildDefault(closed, bounds);
    REQUIRE(blocked.TileCount() == 1);
    texts.Clear();
    REQUIRE(AddNavMeshLabels(blocked, labels, NavDebugDrawOptions{}, nullptr, Center, texts));
    REQUIRE(texts.Labels().Size() == 1);
    const Vec3d top = texts.Labels()[0].location;
    const Vec3d origin = blocked.Origin();
    const NavTileCoord tile = TileAt(blocked, Vec3d(500.0, 500.0, 0.0), DefaultTileWidth);
    CHECK(math::Abs(top.x - (origin.x - (tile.x + 0.5) * DefaultTileWidth)) <= 1.0);
    CHECK(math::Abs(top.y - (origin.y - (tile.y + 0.5) * DefaultTileWidth)) <= 1.0);
    CHECK(top.z >= DefaultLift - HeightTolerance);
}

TEST(NavDebugLabels_DistanceAndLift) {
    NavMesh navMesh = PaintedFloor(NavAreaDefault);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    DebugTextBatch texts(allocator);
    NavDebugLabelOptions labels;
    labels.tiles = true;
    labels.polygonIndices = true;
    NavDebugDrawOptions drawing;
    REQUIRE(AddNavMeshLabels(navMesh, labels, drawing, nullptr, Center, texts));
    const usize all = texts.Labels().Size();
    const double lifted = texts.Labels()[0].location.z;

    // 선 거리 안의 자리만 남는다. 높이는 거리에 들지 않는다.
    texts.Clear();
    drawing.distance = 1000.0;
    const Vec3d above(500.0, 500.0, 1.0e5);
    REQUIRE(AddNavMeshLabels(navMesh, labels, drawing, nullptr, above, texts));
    CHECK(!texts.Labels().IsEmpty() && texts.Labels().Size() < all);
    for (const DebugTextLabel& label : texts.Labels()) {
        const double dx = label.location.x - above.x;
        const double dy = label.location.y - above.y;
        CHECK(math::Sqrt(dx * dx + dy * dy) <= drawing.distance);
    }

    // 0이면 볼 것이 없다.
    texts.Clear();
    drawing.distance = 0.0;
    REQUIRE(AddNavMeshLabels(navMesh, labels, drawing, nullptr, Center, texts));
    CHECK(texts.IsEmpty());

    drawing = NavDebugDrawOptions();
    drawing.offset = 0.0;
    REQUIRE(AddNavMeshLabels(navMesh, labels, drawing, nullptr, Center, texts));
    REQUIRE(texts.Labels().Size() == all);
    CHECK(math::Abs(lifted - texts.Labels()[0].location.z - DefaultLift) <= PositionTolerance);

    texts.Clear();
    NavMesh empty;
    CHECK(AddNavMeshLabels(empty, labels, drawing, nullptr, Center, texts));
    CHECK(texts.IsEmpty());
}

// 상한에 닿으면 가까운 tile이 남는다.
TEST(NavDebugLabels_LimitKeepsNearestTile) {
    NavMesh navMesh = PaintedFloor(NavAreaDefault);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    NavDebugLabelOptions labels;
    labels.tiles = true;
    for (const double side : {WideHalf, -WideHalf}) {
        DebugTextBatch texts(allocator);
        for (usize i = 1; i < DebugTextBatchMaxItems; ++i) {
            texts.AddLine("filler");
        }

        const Vec3d viewer(side, side, 0.0);
        REQUIRE(AddNavMeshLabels(navMesh, labels, NavDebugDrawOptions{}, nullptr, viewer, texts));
        REQUIRE(texts.Labels().Size() == 1);
        CHECK(TileAt(navMesh, texts.Labels()[0].location, DefaultTileWidth) ==
              TileAt(navMesh, viewer, DefaultTileWidth));
    }
}

// 갱신 방식마다의 기본 요약이다.
TEST(NavDebugInformation_BasicLines) {
    const NavMesh navMesh = PaintedFloor(NavAreaDefault);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    DebugTextBatch texts(allocator);
    NavDebugInformation information;
    AddNavMeshInformation(navMesh, information, texts);
    CHECK(ReadsLines(texts, {"Navmesh of agent 0 (Static)", "AgentRadius 34.0, AgentHeight 144.0",
                             "CellSize 19.0, CellHeight 10.0, AgentMaxStepHeight 35.0",
                             "Region part Watershed", "Tile count: 36", "Smart links: 0", ""}));

    texts.Clear();
    information.agent = 2;
    information.generation = NavRuntimeGeneration::Dynamic;
    information.needsRebuild = true;
    information.activeTilesOnly = true;
    information.activeTiles = 9;
    information.invokers = 1;
    information.runningTiles = 2;
    information.smartLinks = 5;
    AddNavMeshInformation(navMesh, information, texts);
    CHECK(ReadsLines(texts, {"*** NAVMESH NEEDS TO BE REBUILT ***", "Navmesh of agent 2 (Dynamic)",
                             "AgentRadius 34.0, AgentHeight 144.0",
                             "CellSize 19.0, CellHeight 10.0, AgentMaxStepHeight 35.0",
                             "Region part Watershed", "Tile count: 36", "Smart links: 5",
                             "Active tiles: 9", "Invoker locations: 1",
                             "Tile jobs running/remaining: 2 / 2", ""}));

    // navmesh가 없는 agent다.
    texts.Clear();
    information = NavDebugInformation();
    information.generation = NavRuntimeGeneration::DynamicModifiersOnly;
    information.waitingTiles = 3;
    AddNavMeshInformation(NavMesh(), information, texts);
    CHECK(ReadsLines(texts, {"Navmesh of agent 0 (DynamicModifiersOnly)", "No navmesh", ""}));
}

// 정한 시간의 통계다. tile 한 변은 9.88 m다.
TEST(NavDebugInformation_BuildTimes) {
    NavMesh navMesh = PaintedFloor(NavAreaDefault);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    Array<NavTileCoord> tiles(allocator);
    REQUIRE(navMesh.AppendTileCoordsNear(Center, 0.0, tiles));
    NavMesh::State& state = *NavMeshInternal::MutableStateOf(navMesh);
    state.tileBuildNanoseconds.Clear();
    DebugTextBatch texts(allocator);
    NavDebugInformation information;
    information.buildTimes = true;
    AddNavMeshInformation(navMesh, information, texts);
    CHECK(HasLine(texts, "Timed tiles: 0") && CountLinesFrom(texts, "Avg") == 0);

    navigation::SetTileBuildTime(state, tiles[0], Millisecond);
    navigation::SetTileBuildTime(state, tiles[1], 3 * Millisecond);
    texts.Clear();
    AddNavMeshInformation(navMesh, information, texts);
    CHECK(HasLine(texts, "Timed tiles: 2"));
    CHECK(HasLine(texts, "Avg tile build time: 2.00 ms"));
    CHECK(HasLine(texts, "Min: 1.00 ms  Max: 3.00 ms"));
    CHECK(HasLine(texts, "Total: 0.004 s"));
    CHECK(HasLine(texts, "Time per 100m2: 2.05 ms"));
    CHECK(HasLine(texts, "Time per km2: 20.489 s"));

    texts.Clear();
    information.buildTimes = false;
    AddNavMeshInformation(navMesh, information, texts);
    CHECK(CountLinesFrom(texts, "Timed tiles") == 0);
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
const DebugTextBatch& TextsOf(AttachFixture& fixture) noexcept {
    DebugTextSubsystem& texts = *fixture.world->GetSubsystem<DebugTextSubsystem>();
    const DebugDrawView view;
    texts.DrawSources(&view);
    return texts.SourceBatch();
}

// 이 글이 든 글자의 수다.
usize CountLabelsWith(AttachFixture& fixture, StringView part) noexcept {
    usize count = 0;
    const DebugTextBatch& texts = TextsOf(fixture);
    for (const DebugTextLabel& label : texts.Labels()) {
        count += texts.TextOf(label).Contains(part) ? 1u : 0u;
    }

    return count;
}

} // namespace

// CVar마다 그 글자만 나오고, navigation.draw가 꺼지면 없다.
TEST(NavDebugLabels_CVarsChooseTexts) {
    AttachFixture fixture(DebugDrawWorld{});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    CHECK(TextsOf(fixture).IsEmpty());
    REQUIRE(Run(fixture, "navigation.draw true"));
    CHECK(TextsOf(fixture).IsEmpty());

    struct LabelVariable {
        StringView name;
        StringView part;
    };
    const LabelVariable variables[] = {{"navigation.draw_tile_labels", ","},
                                       {"navigation.draw_polygon_labels", "Index Tile/Poly: ["},
                                       {"navigation.draw_polygon_costs", "Cost Default/Fixed: ["},
                                       {"navigation.draw_polygon_flags", "Flags Poly/Area: ["},
                                       {"navigation.draw_polygon_areas", "AreaID: 63"},
                                       {"navigation.draw_build_time_labels", " ms"}};
    for (const LabelVariable& variable : variables) {
        char buffer[TextBytes];
        FixedStringBuilder line(buffer);
        line.AppendFormat("{} true", variable.name);
        REQUIRE(Run(fixture, line.View()));
        const usize labels = TextsOf(fixture).Labels().Size();
        CHECK(labels > 0 && CountLabelsWith(fixture, variable.part) == labels);
        CHECK(CountLinesFrom(TextsOf(fixture), "Navmesh of agent") == 0);
        line.Clear();
        line.AppendFormat("{} false", variable.name);
        REQUIRE(Run(fixture, line.View()));
        CHECK(TextsOf(fixture).IsEmpty());
    }

    // 이름은 World의 pool에서 읽는다.
    REQUIRE(Run(fixture, "navigation.draw_polygon_areas true"));
    CHECK(ReadsLines(TextsOf(fixture), {"Areas:", "  63: Default", ""}));
    REQUIRE(Run(fixture, "navigation.draw_polygon_areas false"));

    REQUIRE(Run(fixture, "navigation.draw_information true"));
    CHECK(TextsOf(fixture).Labels().IsEmpty());
    CHECK(CountLinesFrom(TextsOf(fixture), "Navmesh of agent 0") == 1);
    CHECK(CountLinesFrom(TextsOf(fixture), "Timed tiles") == 0);
    REQUIRE(Run(fixture, "navigation.draw_build_times true"));
    CHECK(CountLinesFrom(TextsOf(fixture), "Timed tiles") == 1);
    REQUIRE(Run(fixture, "navigation.draw_build_times false"));
    REQUIRE(Run(fixture, "navigation.draw_build_time_labels true"));
    CHECK(CountLinesFrom(TextsOf(fixture), "Timed tiles") == 1);

    REQUIRE(Run(fixture, "navigation.draw_distance 1000"));
    const usize near = TextsOf(fixture).Labels().Size();
    REQUIRE(Run(fixture, "navigation.draw_distance 5000"));
    CHECK(near > 0 && near < TextsOf(fixture).Labels().Size());

    REQUIRE(Run(fixture, "navigation.draw false"));
    CHECK(TextsOf(fixture).IsEmpty());
}

// 그리는 agent마다 요약이 나오고 사이는 빈 줄이다.
TEST(NavDebugInformation_FollowsChosenAgents) {
    AttachFixture fixture(DebugDrawWorld{.layer = StringView(WalkerRunnerLayer)});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    REQUIRE(Run(fixture, "navigation.draw true") &&
            Run(fixture, "navigation.draw_information true"));
    CHECK(HasLine(TextsOf(fixture), "AgentRadius 34.0, AgentHeight 144.0"));
    CHECK(CountLinesFrom(TextsOf(fixture), "Navmesh of agent") == 1);
    REQUIRE(Run(fixture, "navigation.draw_agent 1"));
    CHECK(HasLine(TextsOf(fixture), "AgentRadius 60.0, AgentHeight 144.0"));
    CHECK(CountLinesFrom(TextsOf(fixture), "Navmesh of agent 1") == 1);
    REQUIRE(Run(fixture, "navigation.draw_agent -1"));
    const DebugTextBatch& both = TextsOf(fixture);
    REQUIRE(CountLinesFrom(both, "Navmesh of agent") == 2);
    usize second = 0;
    for (usize i = 0; i < both.Lines().Size(); ++i) {
        second = LineText(both, both.Lines()[i]).StartsWith("Navmesh of agent 1") ? i : second;
    }

    REQUIRE(second > 0);
    CHECK(LineText(both, both.Lines()[second - 1]).IsEmpty());
    // area 목록이 끼어도 사이는 빈 줄이다.
    REQUIRE(Run(fixture, "navigation.draw_polygon_areas true"));
    const DebugTextBatch& named = TextsOf(fixture);
    REQUIRE(CountLinesFrom(named, "Areas:") == 2);
    for (usize i = 1; i < named.Lines().Size(); ++i) {
        if (LineText(named, named.Lines()[i]).StartsWith("Navmesh of agent") ||
            LineText(named, named.Lines()[i]) == "Areas:") {
            CHECK(LineText(named, named.Lines()[i - 1]).IsEmpty());
        }
    }

    REQUIRE(Run(fixture, "navigation.draw_agent 2"));
    CHECK(TextsOf(fixture).IsEmpty());
}

// 경계가 고정 높이 범위를 벗어나 전체 다시 짓기를 기다리는 동안 알림이 나온다.
TEST(NavDebugInformation_TellsWaitingRebuild) {
    // navmesh의 고정 높이 범위 밖이다.
    constexpr double LiftHeight = 5000.0;
    constexpr StringView Notice = "*** NAVMESH NEEDS TO BE REBUILT ***";
    // 다시 짓기를 미루는 0.5초를 넘기는 Tick 수다.
    constexpr uint32 TicksPastDelay = 32;
    AttachFixture fixture(DebugDrawWorld{.layer = StringView(DynamicLayer)});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay() &&
            fixture.Tick());
    REQUIRE(Run(fixture, "navigation.draw true") &&
            Run(fixture, "navigation.draw_information true"));
    CHECK(!HasLine(TextsOf(fixture), Notice));
    REQUIRE(fixture.world->SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d(0.0, 0.0, LiftHeight), VolumeScale))));
    REQUIRE(fixture.Tick());
    CHECK(HasLine(TextsOf(fixture), Notice));
    for (uint32 tick = 0; tick < TicksPastDelay; ++tick) {
        REQUIRE(fixture.Tick());
    }

    CHECK(!HasLine(TextsOf(fixture), Notice));
}

// 짓는 중인 tile과 기다리는 tile의 수다.
TEST(NavDebugInformation_CountsTileJobs) {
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
    REQUIRE(Run(fixture, "navigation.draw true") &&
            Run(fixture, "navigation.draw_information true"));
    CHECK(CountLinesFrom(TextsOf(fixture), "Tile jobs") == 0);
    // 한 변이 tile보다 길어 tile 여럿에 닿는다.
    REQUIRE(fixture.AddBox(Center, Vec3d(600.0, 600.0, 100.0)) && fixture.Tick());
    REQUIRE(fixture.Navigation().RunningTileJobCount() == 1 && gate.WaitEntered());
    const usize pending = fixture.Navigation().PendingTileCount();
    REQUIRE(pending > 0);
    char buffer[TextBytes];
    FixedStringBuilder expected(buffer);
    expected.AppendFormat("Tile jobs running/remaining: 1 / {}", pending + 1);
    CHECK(HasLine(TextsOf(fixture), expected.View()));
}

// invoker 둘레만 짓는 World는 활성 tile과 invoker 수를 보인다.
TEST(NavDebugInformation_CountsActiveTilesAndSmartLinks) {
    AttachFixture fixture(
        DebugDrawWorld{.layer = StringView(R"({ "Navigation": { "runtimeGeneration": "Dynamic",
                                                 "generateOnlyAroundInvokers": true,
                                                 "activeTilesUpdateInterval": 0 } })")});
    REQUIRE(fixture.ready && fixture.AddWideFloor());
    REQUIRE(!SpawnSmartLevelLink(fixture, true).IsNull() && fixture.world->BeginPlay());
    auto invoker = fixture.world->SpawnActor<Actor>();
    REQUIRE(invoker);
    auto root = fixture.world->AddComponent<SceneComponent>(invoker.Value());
    REQUIRE(root);
    auto rooted = fixture.world->With<Actor>(invoker.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(root.Value()).IsOk();
    });
    REQUIRE(rooted && rooted.Value());
    REQUIRE(Run(fixture, "navigation.draw true") &&
            Run(fixture, "navigation.draw_information true"));
    CHECK(HasLine(TextsOf(fixture), "Active tiles: 0"));
    CHECK(HasLine(TextsOf(fixture), "Invoker locations: 0"));

    NavInvokerSettings settings;
    settings.generationRadius = 1000.0;
    settings.removalRadius = 2000.0;
    REQUIRE(fixture.Navigation().RegisterNavigationInvoker(invoker.Value(), settings));
    REQUIRE(fixture.Tick());
    CHECK(HasLine(TextsOf(fixture), "Invoker locations: 1"));
    CHECK(!HasLine(TextsOf(fixture), "Active tiles: 0"));
    CHECK(CountLinesFrom(TextsOf(fixture), "Active tiles: ") == 1);
    CHECK(HasLine(TextsOf(fixture), "Smart links: 1"));
}

// 셀이 내려가면 그 tile의 글자도 없어지고, 레벨이 가져온 tile에는 지은 시간이 없다.
TEST(NavDebugLabels_FollowStreamedCells) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready && split.cells.Size() == QuadrantCount);
    AttachFixture fixture(DebugDrawWorld{});
    REQUIRE(fixture.ready && !fixture.AdoptMain(split.main.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(Run(fixture, "navigation.draw true") &&
            Run(fixture, "navigation.draw_tile_labels true") &&
            Run(fixture, "navigation.draw_build_time_labels true"));
    CHECK(TextsOf(fixture).IsEmpty());
    ObjectHandle cells[QuadrantCount];
    for (usize cell = 0; cell < QuadrantCount; ++cell) {
        cells[cell] = AdoptCellOf(fixture, split, cell);
        REQUIRE(!cells[cell].IsNull());
    }

    CHECK(TextsOf(fixture).Labels().Size() == split.TileCount());
    CHECK(CountLabelsWith(fixture, " ms") == 0);
    REQUIRE(fixture.world->DestroyLevel(cells[0]) && fixture.Tick());
    CHECK(TextsOf(fixture).Labels().Size() == split.TileCount() - split.chunks[0].tiles.Size());
}

TEST(NavDebugLabels_WorldWithoutSettingsStaysOff) {
    AttachFixture fixture(DebugDrawWorld{.configured = false});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    REQUIRE(Run(fixture, "navigation.draw true") &&
            Run(fixture, "navigation.draw_information true"));
    CHECK(TextsOf(fixture).IsEmpty());
}
#endif

// 글자 목록이 없어도 내비게이션은 서고 선은 그대로 나온다.
TEST(NavDebugLabels_WorldWithoutTextsStillNavigates) {
    AttachFixture fixture(DebugDrawWorld{.texts = false});
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    CHECK(fixture.world->GetSubsystem<DebugTextSubsystem>() == nullptr);
    REQUIRE(Run(fixture, "navigation.draw true") && fixture.Tick());
    CHECK(HasFloorAt(fixture.Navigation(), RingPoint));
}

} // namespace rocks::test::nav_debug_labels_tests_file
