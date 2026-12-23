// 셀로 나눈 레벨 navigation 데이터의 붙이기·떼기 시험이다(Docs/Design/Navigation 8.6·8.10절 NV9b):
// 주 데이터가 만드는 빈 navmesh와 미상주 좌표, 셀마다 붙고 떨어지는 tile, 나누지 않은 데이터와 같은
// 경로, 올라오지 않은 셀의 질의 표지, 맞지 않는 셀 데이터, 종류가 틀린 데이터, 데이터 없는 맵의
// Warning, 주 맵 바꾸기와 옛 셀, 레벨 인스턴스와의 쌓기, 자리 키우기, DynamicModifiersOnly의 짓지
// 않는 좌표와 job.
#include "NavLevelAttachFixture.h"
#include "NavTestGeometry.h"
#include "NavTileJobGate.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavLevelDataSplit.h>
#include <Navigation/NavTileChunk.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/World.h>

namespace rocks::test::nav_streamed_level_tests_file {

using namespace nav_level_attach_fixture;
using nav_tile_job_gate::GateOpener;
using nav_tile_job_gate::TestGate;
using nav_tile_job_gate::TileJobHooksScope;
using nav_tile_job_gate::TileWorkers;

namespace {

// 넓은 바닥(±3000)을 사분면마다 한 묶음으로 나누는 칸(cm)이다.
constexpr double QuadrantChunk = 4000.0;
constexpr usize QuadrantCount = 4;
// 사분면마다 하나인 점(cm)이다.
const Vec3d SouthWest(-2000.0, -2000.0, 0.0);
const Vec3d SouthEast(2000.0, -2000.0, 0.0);
const Vec3d NorthWest(-2000.0, 2000.0, 0.0);
const Vec3d NorthEast(2000.0, 2000.0, 0.0);
const Vec3d QuadrantPoints[] = {SouthWest, SouthEast, NorthWest, NorthEast};
// 작은 투영 범위다(cm — 그 자리의 다각형만 찾는다).
const Vec3d PointExtent(5.0, 5.0, 50.0);
// 바닥 가운데 tile(±1976 cm)을 저장 때 비우는 구멍의 배율이다(기본 반 크기 100).
const Vec3d CenterHoleScale(20.0, 20.0, 3.0);
// 그 안의 점(cm)이다.
const Vec3d CenterPoint(500.0, 500.0, 0.0);
// 구멍 밖 가장자리의 점(cm)이다. 저장 데이터에 tile이 있다.
const Vec3d RingPoint(2500.0, 500.0, 0.0);
// DataWithoutTiles의 바닥 반 크기(cm)다.
constexpr double SmallFloorHalf = 500.0;
// 바닥 전체를 덮는 장애물의 반 크기(cm)다. 바뀌면 모든 좌표를 다시 지으려 한다.
const Vec3d MarkerHalf(3000.0, 3000.0, 50.0);
// 주 맵과 겹치지 않는 자리다(cm).
const Vec3d EastShift(8.0 * DefaultTileWidth, 0.0, 0.0);

// 쿠킹처럼 나눈 데이터다.
struct SplitLevel {
    SplitLevel() noexcept
        : whole(NavigationAllocator()), main(NavigationAllocator()), cells(NavigationAllocator()),
          chunks(NavigationAllocator()) {
    }

    // point가 든 셀이다. 없으면 셀 수다.
    usize CellAt(const Vec3d& point) const noexcept {
        for (usize i = 0; i < chunks.Size(); ++i) {
            const Box<double>& box = chunks[i].content;
            if (point.x >= box.min.x && point.x < box.max.x && point.y >= box.min.y &&
                point.y < box.max.y) {
                return i;
            }
        }

        return chunks.Size();
    }

    usize TileCount() const noexcept {
        usize count = 0;
        for (const NavTileChunk& chunk : chunks) {
            count += chunk.tiles.Size();
        }

        return count;
    }

    Array<uint8> whole;
    Array<uint8> main;
    Array<Array<uint8>> cells;
    Array<NavTileChunk> chunks;
    bool ready = false;
};

SplitLevel Split(Array<uint8>&& whole, double chunkSize) noexcept {
    SplitLevel out;
    out.whole = Move(whole);
    Result<NavLevelData> opened = NavLevelData::Open(out.whole.View());
    if (!opened || !BuildNavTileChunks(opened.Value(), chunkSize, out.chunks)) {
        return out;
    }

    Result<Array<uint8>> main = WriteNavMainData(opened.Value());
    if (!main) {
        return out;
    }

    out.main = Move(main.Value());
    for (const NavTileChunk& chunk : out.chunks) {
        const NavTileChunk* const placed[] = {&chunk};
        Result<Array<uint8>> cell = WriteNavCellData(opened.Value(), placed);
        if (!cell || !out.cells.TryPushBack(Move(cell.Value()))) {
            return out;
        }
    }

    out.ready = !out.cells.IsEmpty();
    return out;
}

Array<uint8> WideFloorData(StringView layer, StringView agentName) noexcept {
    return LevelData(
        WideBox, [](AttachFixture& f) noexcept { return f.AddWideFloor(); }, layer, agentName);
}

// 사분면 넷으로 나눈 넓은 바닥이다.
SplitLevel WideFloor() noexcept {
    return Split(WideFloorData({}, {}), QuadrantChunk);
}

// 가운데를 구멍으로 비우고 지은 넓은 바닥이다.
SplitLevel HoledFloor() noexcept {
    return Split(LevelData(WideBox,
                           [](AttachFixture& f) noexcept {
                               return f.AddWideFloor() &&
                                      !f.AddHole(Vec3d::Zero(), {}, CenterHoleScale).IsNull();
                           }),
                 QuadrantChunk);
}

// tile이 하나도 없는 레벨 데이터다. boxed면 바닥이 없는 자리의 경계 상자가 들었고, 아니면 경계
// volume이 없는 레벨의 데이터다.
Array<uint8> DataWithoutTiles(bool boxed) noexcept {
    Array<uint8> none(NavigationAllocator());
    AttachFixture source;
    if (!source.ready ||
        !source.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ),
                       Vec3d(SmallFloorHalf, SmallFloorHalf, SlabHalfZ)) ||
        !source.world->SpawnActor<NavMeshBoundsVolume>(
            SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale), {})) ||
        !source.world->BeginPlay()) {
        return none;
    }

    NavLevelDataWriter writer;
    const Box<double> boxes[] = {Bounds(2000.0, 2000.0, -300.0, 3400.0, 3400.0, 300.0)};
    if (!writer.AddAgent(source.Navigation().AgentNavMesh(0), {},
                         boxed ? Span<const Box<double>>(boxes) : Span<const Box<double>>(),
                         source.world->Objects().Names())) {
        return none;
    }

    Result<Array<uint8>> bytes = writer.Finish();
    return bytes ? Move(bytes.Value()) : Move(none);
}

// offset으로 옮긴 다리 장면이다.
SplitLevel ShiftedFloors(const Vec3d& offset) noexcept {
    const Box<double> box(FloorsBox.min + offset, FloorsBox.max + offset);
    return Split(
        LevelData(box, [&](AttachFixture& f) noexcept { return f.AddFloors(WideBridge, offset); }),
        QuadrantChunk);
}

// split의 주 데이터 좌표 가운데 agent 0에서 미상주인 수다. navmesh 원점이 데이터 원점일 때 쓴다.
usize UnloadedCount(const NavigationWorldSubsystem& navigation, const SplitLevel& split) noexcept {
    Result<NavLevelData> main = NavLevelData::Open(split.main.View());
    if (!main) {
        return 0;
    }

    usize count = 0;
    for (const NavTileCoord coord : main.Value().Agents()[0].streamed) {
        count += navigation.IsTileUnloaded(0, coord) ? 1u : 0u;
    }

    return count;
}

bool HasFloorAt(NavigationWorldSubsystem& navigation, const Vec3d& point) noexcept {
    return navigation.AgentNavMesh(0).ProjectPoint(point, PointExtent).IsOk();
}

// 셀 cell을 편입한다. 실패하면 빈 handle이다.
ObjectHandle AdoptCellOf(AttachFixture& fixture, const SplitLevel& split, usize cell) noexcept {
    return cell < split.cells.Size()
               ? fixture.AdoptCell(split.cells[cell].View(), static_cast<int32>(cell))
               : ObjectHandle{};
}

bool AdoptAllCells(AttachFixture& fixture, const SplitLevel& split,
                   Array<ObjectHandle>& levels) noexcept {
    for (usize i = 0; i < split.cells.Size(); ++i) {
        const ObjectHandle level = AdoptCellOf(fixture, split, i);
        if (level.IsNull() || !levels.TryPushBack(level)) {
            return false;
        }
    }

    return true;
}

// 대기와 job이 끝날 때까지 Tick한다.
bool SettleTiles(AttachFixture& fixture) noexcept {
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    for (int i = 0; i < MaxSettleTicks; ++i) {
        navigation.WaitForTileJobs();
        if (!fixture.Tick()) {
            return false;
        }

        if (navigation.PendingTileCount() + navigation.RunningTileJobCount() == 0) {
            return true;
        }
    }

    return false;
}

// 바닥 전체를 덮는 장애물을 켠다. DynamicModifiersOnly가 그 안의 모든 좌표를 쌓는다.
bool TouchWholeFloor(AttachFixture& fixture) noexcept {
    auto actor = fixture.world->SpawnActor<Actor>();
    if (!actor) {
        return false;
    }

    auto marker = fixture.world->AddComponent<BoxComponent>(actor.Value());
    if (!marker) {
        return false;
    }

    auto placed = fixture.world->With<BoxComponent>(marker.Value(), [](BoxComponent& box) noexcept {
        return box.SetRelativeLocation(Vec3d(0.0, 0.0, MarkerHalf.z)).IsOk() &&
               box.SetBoxExtent(MarkerHalf).IsOk();
    });
    return placed && placed.Value() &&
           fixture.world
               ->With<BoxComponent>(
                   marker.Value(), [](BoxComponent& box) noexcept { box.SetDynamicObstacle(true); })
               .IsOk();
}

} // namespace

// 주 데이터는 tile 없이 navmesh와 좌표 목록만 만든다. 형상으로 짓지 않고, 모든 자리가 미상주다.
TEST(NavStreamedLevel_MainMakesEmptyNavMesh) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    REQUIRE(split.cells.Size() == QuadrantCount);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    const NavMesh& navMesh = navigation.AgentNavMesh(0);
    REQUIRE(navMesh.IsValid());
    CHECK(navMesh.TileCount() == 0u);
    CHECK(navMesh.TilePoolSize() == split.TileCount());
    CHECK(navigation.AttachedLevelCount() == 1u);
    CHECK(UnloadedCount(navigation, split) == split.TileCount());

    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(fixture.Tick());
    CHECK(navigation.BuildCount() == 0u);
    CHECK(navMesh.TileCount() == 0u);
    const NavPathResult path =
        fixture.world->GetNavigationSystem()->FindPath(PathQuery(SouthWest, NorthEast));
    CHECK(path.result == NavQueryResult::Fail);
    CHECK(path.startNotNavigable);
    CHECK(path.needsStreaming);
}

// 셀이 오르면 그 셀의 tile만 붙고, 내려가면 그 자리만 미상주로 돌아간다.
TEST(NavStreamedLevel_CellsAttachAndDetach) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    const NavMesh& navMesh = navigation.AgentNavMesh(0);
    const usize total = split.TileCount();
    for (const Vec3d& point : QuadrantPoints) {
        const usize cell = split.CellAt(point);
        REQUIRE(cell < split.cells.Size());
        const usize tiles = split.chunks[cell].tiles.Size();
        // 내린 셀을 다시 올려도 같다.
        for (int round = 0; round < 2; ++round) {
            const ObjectHandle level = AdoptCellOf(fixture, split, cell);
            REQUIRE(!level.IsNull());
            CHECK(navMesh.TileCount() == tiles);
            CHECK(UnloadedCount(navigation, split) == total - tiles);
            CHECK(navigation.AttachedLevelCount() == 2u);
            for (const Vec3d& other : QuadrantPoints) {
                CHECK(HasFloorAt(navigation, other) == (split.CellAt(other) == cell));
            }

            REQUIRE(fixture.world->DestroyLevel(level));
            CHECK(navMesh.TileCount() == 0u);
            CHECK(UnloadedCount(navigation, split) == total);
            CHECK(navigation.AttachedLevelCount() == 1u);
        }
    }

    CHECK(navigation.BuildCount() == 0u);
}

// 모든 셀을 올린 navmesh는 나누지 않은 데이터를 붙인 것과 같은 tile, 같은 경로다(전용 서버).
TEST(NavStreamedLevel_AllCellsMatchTheWhole) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    AttachFixture whole;
    REQUIRE(whole.ready);
    REQUIRE(!whole.AdoptLevel(split.whole.View()).IsNull());
    REQUIRE(whole.world->BeginPlay());

    AttachFixture streamed;
    REQUIRE(streamed.ready);
    REQUIRE(!streamed.AdoptMain(split.main.View()).IsNull());
    SystemAllocator allocator;
    Array<ObjectHandle> levels(allocator);
    REQUIRE(AdoptAllCells(streamed, split, levels));
    REQUIRE(streamed.world->BeginPlay());
    const NavMesh& a = whole.Navigation().AgentNavMesh(0);
    const NavMesh& b = streamed.Navigation().AgentNavMesh(0);
    CHECK(a.Origin() == b.Origin());
    CHECK(b.TileCount() == split.TileCount());
    CHECK(SameBytes(TileBytes(a), TileBytes(b)));
    CHECK(UnloadedCount(streamed.Navigation(), split) == 0u);
    for (const Vec3d& start : QuadrantPoints) {
        for (const Vec3d& end : QuadrantPoints) {
            const NavPathResult one =
                whole.world->GetNavigationSystem()->FindPath(PathQuery(start, end));
            const NavPathResult two =
                streamed.world->GetNavigationSystem()->FindPath(PathQuery(start, end));
            CHECK(one.result == NavQueryResult::Success);
            CHECK(two.result == one.result);
            CHECK(two.partial == one.partial);
            CHECK(!two.needsStreaming);
        }
    }
}

// 한 번도 오르지 않은 셀을 지나는 경로와 raycast는 needsStreaming이고, 셀이 오르면 아니다.
TEST(NavStreamedLevel_QueriesReportCellsThatAreNotLoaded) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    REQUIRE(!AdoptCellOf(fixture, split, split.CellAt(SouthWest)).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    NavigationSystem& queries = *fixture.world->GetNavigationSystem();
    {
        const NavPathResult path = queries.FindPath(PathQuery(SouthWest, SouthEast));
        CHECK(path.needsStreaming);
        CHECK((path.result == NavQueryResult::Fail || path.partial));
        const NavRaycastResult ray = queries.Raycast(SouthWest, SouthEast);
        CHECK(ray.hit);
        CHECK(ray.needsStreaming);
    }

    REQUIRE(!AdoptCellOf(fixture, split, split.CellAt(SouthEast)).IsNull());
    const NavPathResult path = queries.FindPath(PathQuery(SouthWest, SouthEast));
    CHECK(path.result == NavQueryResult::Success);
    CHECK(!path.partial);
    CHECK(!path.needsStreaming);
    CHECK(!queries.Raycast(SouthWest, SouthEast).hit);
}

// 주 데이터와 지문·원점이 다르거나, 주 데이터가 적지 않은 좌표가 든 셀은 알리고 쓰지 않는다.
TEST(NavStreamedLevel_DropsCellsOfAnotherCook) {
    const SplitLevel walker =
        Split(WideFloorData(StringView(WalkerLayer), "Walker"), QuadrantChunk);
    REQUIRE(walker.ready);
    const usize cell = walker.CellAt(NorthEast);
    {
        // 반경이 다른 설정으로 지은 셀이다.
        const SplitLevel other =
            Split(WideFloorData(StringView(WideWalkerLayer), "Walker"), QuadrantChunk);
        REQUIRE(other.ready);
        CapturedWarnings warnings("does not match the data of the main level");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        AttachFixture fixture{StringView(WalkerLayer)};
        REQUIRE(fixture.ready);
        REQUIRE(!fixture.AdoptMain(walker.main.View()).IsNull());
        REQUIRE(!AdoptCellOf(fixture, other, other.CellAt(NorthEast)).IsNull());
        CHECK(warnings.Count() == 1u);
        CHECK(fixture.Navigation().AttachedLevelCount() == 1u);
        CHECK(fixture.Navigation().AgentNavMesh(0).TileCount() == 0u);
        // 맞는 셀은 붙는다.
        REQUIRE(!AdoptCellOf(fixture, walker, cell).IsNull());
        CHECK(fixture.Navigation().AttachedLevelCount() == 2u);
        CHECK(warnings.Count() == 1u);
    }

    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    {
        const SplitLevel shifted = ShiftedFloors(ShiftedLevel);
        REQUIRE(shifted.ready);
        CapturedWarnings warnings("does not match the data of the main level");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
        REQUIRE(!AdoptCellOf(fixture, shifted, 0).IsNull());
        CHECK(warnings.Count() == 1u);
        CHECK(fixture.Navigation().AgentNavMesh(0).TileCount() == 0u);
    }

    // 같은 navmesh에서 서쪽 상자만 쓴 데이터다. 동쪽 셀의 좌표를 모른다.
    const Box<double> westBox = Bounds(-3500.0, -3500.0, -300.0, -1300.0, 3500.0, 300.0);
    const SplitLevel west =
        Split(LevelData(westBox, [](AttachFixture& f) noexcept { return f.AddWideFloor(); }),
              QuadrantChunk);
    REQUIRE(west.ready);
    CapturedWarnings warnings("that the main level does not list");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptMain(west.main.View()).IsNull());
    REQUIRE(!AdoptCellOf(fixture, split, split.CellAt(NorthEast)).IsNull());
    CHECK(warnings.Count() == 1u);
    CHECK(fixture.Navigation().AgentNavMesh(0).TileCount() == 0u);
}

// 주 데이터가 현재 설정과 맞지 않으면 한 번만 알린다. 셀마다 되풀이하지 않는다.
TEST(NavStreamedLevel_UnusableMainDataWarnsOnce) {
    const SplitLevel other =
        Split(WideFloorData(StringView(WideWalkerLayer), "Walker"), QuadrantChunk);
    REQUIRE(other.ready);
    CapturedWarnings warnings("Navigation data of");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture{StringView(WalkerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptMain(other.main.View()).IsNull());
    CHECK(warnings.Count() == 1u);
    SystemAllocator allocator;
    Array<ObjectHandle> levels(allocator);
    REQUIRE(AdoptAllCells(fixture, other, levels));
    CHECK(warnings.Count() == 1u);
    CHECK(fixture.Navigation().AttachedLevelCount() == 0u);
}

// 지원 agent 하나의 데이터가 빠진 맵은 주 데이터를 붙일 때 한 번 알린다. 셀은 조용하다.
TEST(NavStreamedLevel_MissingAgentWarnsOnce) {
    const SplitLevel walker =
        Split(WideFloorData(StringView(WalkerLayer), "Walker"), QuadrantChunk);
    REQUIRE(walker.ready);
    CapturedWarnings warnings("Navigation data of");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptMain(walker.main.View()).IsNull());
    CHECK(warnings.Count() == 1u);
    SystemAllocator allocator;
    Array<ObjectHandle> levels(allocator);
    REQUIRE(AdoptAllCells(fixture, walker, levels));
    CHECK(warnings.Count() == 1u);
    CHECK(fixture.Navigation().AgentNavMesh(0).TileCount() == walker.TileCount());
    CHECK(!fixture.Navigation().AgentNavMesh(1).IsValid());
}

// 종류와 Level이 맞지 않으면 알리고 쓰지 않는다.
TEST(NavStreamedLevel_RejectsDataOfTheWrongKind) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    {
        CapturedWarnings warnings("the data is dropped");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(!fixture.AdoptLevel(split.main.View()).IsNull());
        CHECK(warnings.Count() == 1u);
        REQUIRE(!fixture.AdoptLevel(split.cells[0].View()).IsNull());
        CHECK(warnings.Count() == 2u);
        REQUIRE(!fixture.AdoptMain(split.cells[0].View()).IsNull());
        CHECK(warnings.Count() == 3u);
        CHECK(fixture.Navigation().AttachedLevelCount() == 0u);
        CHECK(!fixture.Navigation().AgentNavMesh(0).IsValid());
    }

    CapturedWarnings warnings("navigation data that is not cell data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    REQUIRE(!fixture.AdoptCell(split.whole.View(), 0).IsNull());
    REQUIRE(!fixture.AdoptCell(split.main.View(), 1).IsNull());
    CHECK(warnings.Count() == 2u);
    CHECK(fixture.Navigation().AttachedLevelCount() == 1u);
    CHECK(fixture.Navigation().AgentNavMesh(0).TileCount() == 0u);
}

// 읽을 수 없는 셀 데이터는 그 셀만 빈다.
TEST(NavStreamedLevel_CorruptCellLeavesTheOthers) {
    SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    const usize broken = split.CellAt(SouthWest);
    const usize intact = split.CellAt(NorthEast);
    REQUIRE(broken < split.cells.Size());
    split.cells[broken][0] = static_cast<uint8>(split.cells[broken][0] ^ 0xffu);
    CapturedWarnings warnings("could not be opened");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    REQUIRE(!AdoptCellOf(fixture, split, broken).IsNull());
    REQUIRE(!AdoptCellOf(fixture, split, intact).IsNull());
    CHECK(warnings.Count() == 1u);
    CHECK(!HasFloorAt(fixture.Navigation(), SouthWest));
    CHECK(HasFloorAt(fixture.Navigation(), NorthEast));
    CHECK(UnloadedCount(fixture.Navigation(), split) ==
          split.TileCount() - split.chunks[intact].tiles.Size());
}

// 스트리밍하는 맵에 데이터가 없으면 형상으로 지으며 한 번만 알린다. 셀은 알리지 않는다.
TEST(NavStreamedLevel_MapWithoutDataWarnsOnce) {
    CapturedWarnings warnings("navigation data");
    CapturedWarnings streamed("The streamed map has no navigation data");
    REQUIRE(warnings.ready);
    REQUIRE(streamed.ready);
    {
        LogInstallScope installed(streamed.logs);
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.AddWideFloor());
        REQUIRE(!fixture.AdoptMain({}).IsNull());
        REQUIRE(fixture.world->BeginPlay());
        CHECK(streamed.Count() == 1u);
        CHECK(fixture.Navigation().BuildCount() == 1u);
    }

    LogInstallScope installed(warnings.logs);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(!fixture.AdoptMain({}).IsNull());
    REQUIRE(!fixture.AdoptCell({}, 0).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(warnings.Count() == 1u);
    REQUIRE(!fixture.AdoptCell({}, 1).IsNull());
    CHECK(warnings.Count() == 1u);
    CHECK(HasFloorAt(fixture.Navigation(), SouthWest));
}

// 데이터가 있는 맵에서 데이터 없는 셀은 tile이 없는 셀이다. 알리지 않고 아무것도 바꾸지 않는다.
TEST(NavStreamedLevel_CellWithoutDataIsQuiet) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    CapturedWarnings warnings("navigation data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    const ObjectHandle empty = fixture.AdoptCell({}, static_cast<int32>(split.cells.Size()));
    REQUIRE(!empty.IsNull());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(fixture.Navigation().AttachedLevelCount() == 1u);
    REQUIRE(fixture.world->DestroyLevel(empty));
    CHECK(UnloadedCount(fixture.Navigation(), split) == split.TileCount());
    CHECK(warnings.Count() == 0u);
}

// 경계 volume이 없는 맵과, 경계는 있지만 tile이 없는 맵은 셀로 나누지 않는다. 셀이 올라와도 알릴
// 것이 없다.
TEST(NavStreamedLevel_MapWithoutTilesIsQuiet) {
    for (const bool boxed : {false, true}) {
        const Array<uint8> data = DataWithoutTiles(boxed);
        REQUIRE(!data.IsEmpty());
        CapturedWarnings warnings("navigation data");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        REQUIRE(!fixture.AdoptMain(data.View()).IsNull());
        REQUIRE(!fixture.AdoptCell({}, 0).IsNull());
        REQUIRE(fixture.world->BeginPlay());
        const ObjectHandle level = fixture.AdoptCell({}, 1);
        REQUIRE(!level.IsNull());
        REQUIRE(fixture.Tick());
        CHECK(navigation.AttachedLevelCount() == (boxed ? 1u : 0u));
        CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
        REQUIRE(fixture.world->DestroyLevel(level));
        CHECK(warnings.Count() == 0u);
    }
}

// 주 Level이 먼저 내려가면 좌표 목록을 잊는다. 남은 셀이 내려가도 미상주가 생기지 않는다.
TEST(NavStreamedLevel_MainRemovedBeforeItsCells) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const ObjectHandle main = fixture.AdoptMain(split.main.View());
    REQUIRE(!main.IsNull());
    const usize cell = split.CellAt(SouthWest);
    const ObjectHandle level = AdoptCellOf(fixture, split, cell);
    REQUIRE(!level.IsNull());
    REQUIRE(fixture.world->BeginPlay());

    REQUIRE(fixture.world->DestroyLevel(main));
    CHECK(UnloadedCount(navigation, split) == 0u);
    CHECK(navigation.AgentNavMesh(0).TileCount() == split.chunks[cell].tiles.Size());
    REQUIRE(fixture.world->DestroyLevel(level));
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(UnloadedCount(navigation, split) == 0u);
    CHECK(navigation.AttachedLevelCount() == 0u);
    // 주 데이터가 없는 동안 온 셀은 붙지 않는다.
    REQUIRE(!AdoptCellOf(fixture, split, cell).IsNull());
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
}

// 옛 셀이 남은 채 원점이 다른 맵으로 바꾼다. 새 맵은 자기 원점의 navmesh로 시작하고, 옛 셀이
// 내려가도 새 맵의 tile과 미상주 좌표가 그대로다.
TEST(NavStreamedLevel_MapChangeDropsOldCells) {
    const SplitLevel first = WideFloor();
    const SplitLevel second = ShiftedFloors(ShiftedLevel);
    REQUIRE(first.ready);
    REQUIRE(second.ready);
    Result<NavLevelData> secondMain = NavLevelData::Open(second.main.View());
    REQUIRE(secondMain);
    const Vec3d secondOrigin = secondMain.Value().Agents()[0].origin;
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const ObjectHandle oldMain = fixture.AdoptMain(first.main.View());
    REQUIRE(!oldMain.IsNull());
    CHECK(!(navigation.AgentNavMesh(0).Origin() == secondOrigin));
    SystemAllocator allocator;
    Array<ObjectHandle> oldCells(allocator);
    REQUIRE(AdoptAllCells(fixture, first, oldCells));
    REQUIRE(fixture.world->DestroyLevel(oldMain));
    REQUIRE(fixture.world->Settle());

    REQUIRE(!fixture.AdoptMain(second.main.View()).IsNull());
    CHECK(navigation.AgentNavMesh(0).Origin() == secondOrigin);
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(navigation.AttachedLevelCount() == 1u);
    CHECK(UnloadedCount(navigation, second) == second.TileCount());
    Array<ObjectHandle> newCells(allocator);
    REQUIRE(AdoptAllCells(fixture, second, newCells));
    CHECK(navigation.AgentNavMesh(0).TileCount() == second.TileCount());

    // 새 셀 하나를 내려 미상주 좌표를 둔 뒤 옛 셀을 모두 내린다.
    REQUIRE(fixture.world->DestroyLevel(newCells[0]));
    const usize unloaded = second.chunks[0].tiles.Size();
    CHECK(UnloadedCount(navigation, second) == unloaded);
    for (const ObjectHandle old : oldCells) {
        REQUIRE(fixture.world->DestroyLevel(old));
    }

    CHECK(navigation.AgentNavMesh(0).TileCount() == second.TileCount() - unloaded);
    CHECK(UnloadedCount(navigation, second) == unloaded);
    REQUIRE(!AdoptCellOf(fixture, second, 0).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(navigation.BuildCount() == 0u);
    CHECK(Crosses(*fixture.world->GetNavigationSystem(), ShiftedLevel));
}

// 셀로 나누지 않은 맵에서 나눈 맵으로 바꿔도 빈 navmesh를 새로 만든다.
TEST(NavStreamedLevel_FollowsMapThatWasNotSplit) {
    const SplitLevel first = WideFloor();
    const SplitLevel second = ShiftedFloors(ShiftedLevel);
    REQUIRE(first.ready);
    REQUIRE(second.ready);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const ObjectHandle main = fixture.AdoptMain(first.whole.View());
    REQUIRE(!main.IsNull());
    CHECK(navigation.AgentNavMesh(0).TileCount() == first.TileCount());
    REQUIRE(fixture.world->DestroyLevel(main));
    REQUIRE(fixture.world->Settle());
    REQUIRE(!fixture.AdoptMain(second.main.View()).IsNull());
    Result<NavLevelData> opened = NavLevelData::Open(second.main.View());
    REQUIRE(opened);
    CHECK(navigation.AgentNavMesh(0).Origin() == opened.Value().Agents()[0].origin);
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(UnloadedCount(navigation, second) == second.TileCount());
}

// 따로 편입한 레벨 인스턴스의 데이터와 셀의 tile이 같은 좌표에 쌓인다. 어느 쪽이 먼저 오고 가도
// 남은 쪽의 tile이 보인다.
TEST(NavStreamedLevel_StacksWithLevelInstances) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    const usize total = split.TileCount();
    const usize cell = split.CellAt(SouthWest);
    const usize cellTiles = split.chunks[cell].tiles.Size();
    {
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
        const ObjectHandle level = AdoptCellOf(fixture, split, cell);
        const ObjectHandle instance = fixture.AdoptLevel(split.whole.View());
        REQUIRE(!level.IsNull());
        REQUIRE(!instance.IsNull());
        CHECK(navigation.AgentNavMesh(0).TileCount() == total);
        CHECK(UnloadedCount(navigation, split) == 0u);
        REQUIRE(fixture.world->DestroyLevel(instance));
        CHECK(navigation.AgentNavMesh(0).TileCount() == cellTiles);
        CHECK(HasFloorAt(navigation, SouthWest));
        CHECK(UnloadedCount(navigation, split) == total - cellTiles);
    }

    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    // 인스턴스가 먼저 있으면 주 데이터는 그 navmesh에 붙고, 이미 tile이 있는 좌표는 미상주가
    // 아니다.
    const ObjectHandle instance = fixture.AdoptLevel(split.whole.View());
    REQUIRE(!instance.IsNull());
    const ObjectHandle main = fixture.AdoptMain(split.main.View());
    REQUIRE(!main.IsNull());
    CHECK(navigation.AgentNavMesh(0).TileCount() == total);
    CHECK(UnloadedCount(navigation, split) == 0u);
    const ObjectHandle level = AdoptCellOf(fixture, split, cell);
    REQUIRE(!level.IsNull());
    CHECK(navigation.AgentNavMesh(0).TileCount() == total);
    REQUIRE(fixture.world->DestroyLevel(level));
    CHECK(navigation.AgentNavMesh(0).TileCount() == total);
    CHECK(UnloadedCount(navigation, split) == 0u);
    REQUIRE(fixture.world->DestroyLevel(main));
    CHECK(navigation.AgentNavMesh(0).TileCount() == total);
    CHECK(HasFloorAt(navigation, SouthWest));
}

// 주 데이터가 잡은 자리를 다른 레벨이 쓰면 셀을 붙일 때 자리를 키운다.
TEST(NavStreamedLevel_CellsGrowTheTilePool) {
    const SplitLevel split = WideFloor();
    const SplitLevel shifted = ShiftedFloors(EastShift);
    REQUIRE(split.ready);
    REQUIRE(shifted.ready);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    REQUIRE(!fixture.AdoptLevel(shifted.whole.View()).IsNull());
    const uint32 pool = navigation.AgentNavMesh(0).TilePoolSize();
    REQUIRE(pool == split.TileCount());
    SystemAllocator allocator;
    Array<ObjectHandle> levels(allocator);
    REQUIRE(AdoptAllCells(fixture, split, levels));
    CHECK(navigation.AgentNavMesh(0).TilePoolSize() > pool);
    CHECK(navigation.AgentNavMesh(0).TileCount() == split.TileCount() + shifted.TileCount());
    REQUIRE(fixture.world->BeginPlay());
    NavigationSystem& queries = *fixture.world->GetNavigationSystem();
    CHECK(Crosses(queries, EastShift));
    const NavPathResult path = queries.FindPath(PathQuery(SouthWest, NorthEast));
    CHECK(path.result == NavQueryResult::Success);
    CHECK(!path.partial);
}

// 셀 tile의 smart link는 주인이 다른 셀에 있을 수 있어 편입 끝에 알리지 않는다. 주인이 오면 열린다.
TEST(NavStreamedLevel_CellLinksWaitForTheirOwner) {
    const SplitLevel split = Split(SmartLinkLevelData(true), QuadrantChunk);
    REQUIRE(split.ready);
    CapturedWarnings warnings("with no registered link");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle main = fixture.AdoptMain(split.main.View());
    REQUIRE(!main.IsNull());
    fixture.FinishAdoption(main);
    SystemAllocator allocator;
    Array<ObjectHandle> levels(allocator);
    REQUIRE(AdoptAllCells(fixture, split, levels));
    for (const ObjectHandle level : levels) {
        fixture.FinishAdoption(level);
    }

    REQUIRE(fixture.world->BeginPlay());
    CHECK(!Crosses(*fixture.world->GetNavigationSystem()));
    REQUIRE(!SpawnSmartLevelLink(fixture, true).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(Crosses(*fixture.world->GetNavigationSystem()));
    CHECK(warnings.Count() == 0u);
}

// 바뀜이 맵 전체를 덮어도 올라오지 않은 셀의 좌표는 짓지 않는다. 저장할 때 비어 있던 좌표는 짓고,
// 그 tile은 주 Level이 내려가면 지워진다. 주 맵이 다시 오지 않으므로 미상주로 두지 않는다.
TEST(NavStreamedLevel_ModifiersOnlySkipsCellsThatAreNotLoaded) {
    const SplitLevel split = HoledFloor();
    REQUIRE(split.ready);
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(fixture.AddWideFloor());
    const ObjectHandle main = fixture.AdoptMain(split.main.View());
    REQUIRE(!main.IsNull());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(!HasFloorAt(navigation, CenterPoint));
    REQUIRE(TouchWholeFloor(fixture));
    REQUIRE(SettleTiles(fixture));
    CHECK(HasFloorAt(navigation, CenterPoint));
    CHECK(!HasFloorAt(navigation, RingPoint));
    CHECK(UnloadedCount(navigation, split) == split.TileCount());

    // 셀이 오르면 저장한 tile이 보이고, 그 뒤의 바뀜은 그 tile도 다시 짓는다.
    const ObjectHandle level = AdoptCellOf(fixture, split, split.CellAt(RingPoint));
    REQUIRE(!level.IsNull());
    CHECK(HasFloorAt(navigation, RingPoint));
    REQUIRE(!fixture.AddHole(RingPoint).IsNull());
    REQUIRE(SettleTiles(fixture));
    CHECK(!HasFloorAt(navigation, RingPoint));

    REQUIRE(fixture.world->DestroyLevel(level));
    const NavTileCoord center = TileAt(navigation.AgentNavMesh(0), CenterPoint, DefaultTileWidth);
    REQUIRE(fixture.world->DestroyLevel(main));
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(!navigation.IsTileUnloaded(0, center));
}

namespace {

// 남서 셀의 tile을 짓는 동안 other면 북동 셀을 올린다. 끝까지 돌린 뒤 job 몸체가 지나간 수다
// (실패면 0). 남서쪽 구멍이 반영됐는지를 holed에 적는다.
uint32 JobsWhileCellAttaches(const SplitLevel& split, bool other, bool& holed) noexcept {
    TileWorkers workers(1);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    AttachFixture fixture(StringView(ModifiersOnlyLayer), WorldKind::Game, &workers.scheduler);
    GateOpener opener(gate);
    if (!workers.started || !fixture.ready || !fixture.AddWideFloor() ||
        fixture.AdoptMain(split.main.View()).IsNull() ||
        AdoptCellOf(fixture, split, split.CellAt(SouthWest)).IsNull() ||
        !fixture.world->BeginPlay() || fixture.AddHole(SouthWest).IsNull() || !fixture.Tick() ||
        fixture.Navigation().RunningTileJobCount() == 0 || !gate.WaitEntered()) {
        return 0;
    }

    if (other && AdoptCellOf(fixture, split, split.CellAt(NorthEast)).IsNull()) {
        return 0;
    }

    gate.Open();
    if (!SettleTiles(fixture)) {
        return 0;
    }

    holed = !HasFloorAt(fixture.Navigation(), SouthWest);
    return gate.Entries();
}

} // namespace

// 셀을 붙이는 일은 무관한 좌표를 짓는 job의 결과를 버리지 않는다(버리면 job이 더 지나간다).
TEST(NavStreamedLevel_CellAttachKeepsJobsOfOtherTiles) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    bool controlHoled = false;
    bool holed = false;
    const uint32 control = JobsWhileCellAttaches(split, false, controlHoled);
    const uint32 attached = JobsWhileCellAttaches(split, true, holed);
    REQUIRE(control > 0u);
    CHECK(attached == control);
    CHECK(controlHoled);
    CHECK(holed);
}

namespace {

// 레벨 인스턴스의 tile을 다시 짓는 동안 covers면 같은 좌표에 셀을 올린다. 끝까지 돌린 뒤 job
// 몸체가 지나간 수다(실패면 0). 구멍이 반영됐는지를 holed에 적는다.
uint32 JobsWhileCellCovers(const SplitLevel& split, bool covers, bool& holed) noexcept {
    TileWorkers workers(1);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    AttachFixture fixture(StringView(ModifiersOnlyLayer), WorldKind::Game, &workers.scheduler);
    GateOpener opener(gate);
    if (!workers.started || !fixture.ready || !fixture.AddWideFloor() ||
        fixture.AdoptMain(split.main.View()).IsNull() ||
        fixture.AdoptLevel(split.whole.View()).IsNull() || !fixture.world->BeginPlay() ||
        fixture.AddHole(SouthWest).IsNull() || !fixture.Tick() ||
        fixture.Navigation().RunningTileJobCount() == 0 || !gate.WaitEntered()) {
        return 0;
    }

    if (covers && AdoptCellOf(fixture, split, split.CellAt(SouthWest)).IsNull()) {
        return 0;
    }

    gate.Open();
    if (!SettleTiles(fixture)) {
        return 0;
    }

    holed = !HasFloorAt(fixture.Navigation(), SouthWest);
    return gate.Entries();
}

} // namespace

// 짓는 중인 좌표에 셀이 붙으면 그 결과를 버리고 다시 짓는다.
TEST(NavStreamedLevel_CellAttachDropsJobsOfItsTiles) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    bool controlHoled = false;
    bool holed = false;
    const uint32 control = JobsWhileCellCovers(split, false, controlHoled);
    const uint32 covered = JobsWhileCellCovers(split, true, holed);
    REQUIRE(control > 0u);
    CHECK(covered > control);
    CHECK(controlHoled);
    CHECK(holed);
}

// 짓는 중인 셀을 내리면 그 결과를 버린다. 좌표는 미상주이고 tile이 되살아나지 않는다.
TEST(NavStreamedLevel_CellDetachDropsItsJobs) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    TileWorkers workers(1);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    AttachFixture fixture(StringView(ModifiersOnlyLayer), WorldKind::Game, &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    const ObjectHandle level = AdoptCellOf(fixture, split, split.CellAt(SouthWest));
    REQUIRE(!level.IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(!fixture.AddHole(SouthWest).IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(navigation.RunningTileJobCount() > 0u);
    REQUIRE(gate.WaitEntered());

    REQUIRE(fixture.world->DestroyLevel(level));
    gate.Open();
    REQUIRE(SettleTiles(fixture));
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(UnloadedCount(navigation, split) == split.TileCount());
}

} // namespace rocks::test::nav_streamed_level_tests_file
