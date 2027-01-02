// 셀 tile을 여러 Tick에 나눠 붙이고 떼는 시험이다(Docs/Design/Navigation 8.6.1·8.10절 NV9e):
// Tick마다 정한 수, 셀과 agent가 나눠 쓰는 상한, 붙는 동안의 질의, 한 번에 끝내는 때, 붙이거나 떼는
// 도중의 셀·주 Level·레벨 인스턴스·새 맵, 뒤쪽 tile의 손상, 줄에 있는 동안의 바뀜, 데이터 byte의
// 소유.
#include "NavLevelAttachFixture.h"
#include "NavMapSettingsTestSupport.h"
#include "NavStreamedLevelFixture.h"
#include "NavTestGeometry.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/Streaming/StreamingBlockScope.h>
#include <World/World.h>
#include <string.h>

namespace rocks::test::nav_streamed_attach_tests_file {

using namespace nav_streamed_level_fixture;

namespace {

// LimitedLayer가 한 Tick에 붙이는 tile 수다. 사분면 하나의 tile 수보다 작아야 한다.
constexpr usize TilesPerTick = 3;
constexpr const char* LimitedLayer = R"({ "Navigation": { "maxStreamedTilesPerTick": 3 } })";
constexpr const char* LimitedModifiersOnlyLayer = R"({
  "Navigation": { "runtimeGeneration": "DynamicModifiersOnly", "maxStreamedTilesPerTick": 3 }
})";
constexpr const char* LimitedWalkerRunnerLayer = R"({
  "Navigation": { "maxStreamedTilesPerTick": 3,
                  "supportedAgents": [ { "name": "Walker" },
                                       { "name": "Runner", "agent": { "radius": 60 } } ] }
})";
constexpr const char* LimitedWalkerRunnerModifiersLayer = R"({
  "Navigation": { "runtimeGeneration": "DynamicModifiersOnly", "maxStreamedTilesPerTick": 3,
                  "supportedAgents": [ { "name": "Walker" },
                                       { "name": "Runner", "agent": { "radius": 60 } } ] }
})";
// 남서 셀에서 맨 뒤에 붙고 떨어지는 tile 안의 점이다(cm). tile은 Recast 좌표의 y, x 순인데 두 축이
// 엔진과 반대라, 남서 셀에서는 원점에서 먼 쪽이 뒤다.
const Vec3d LastTilePoint(-2500.0, -2500.0, 0.0);
// 손상 시험이 덮어쓰는 byte 값이다.
constexpr int ScribbleByte = 0xFF;

// 주 데이터를 붙이고 게임을 시작한 World다.
struct PlayingMap {
    explicit PlayingMap(const SplitLevel& split, const char* layer) noexcept
        : fixture(StringView(layer)) {
        if (!fixture.ready || !fixture.AddWideFloor()) {
            return;
        }

        main = fixture.AdoptMain(split.main.View());
        ready = !main.IsNull() && fixture.world->BeginPlay().IsOk();
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return fixture.Navigation();
    }

    usize TileCount() noexcept {
        return Navigation().AgentNavMesh(0).TileCount();
    }

    // 붙일 tile이 남지 않을 때까지 Tick한다. 돈 Tick 수다(끝나지 않으면 MaxSettleTicks).
    int TickUntilAttached() noexcept {
        for (int i = 0; i < MaxSettleTicks; ++i) {
            if (!Navigation().HasPendingLevelTiles()) {
                return i;
            }

            if (!fixture.Tick()) {
                return MaxSettleTicks;
            }
        }

        return MaxSettleTicks;
    }

    // agent 0의 tile이 count개가 될 때까지 Tick한다.
    bool TickUntilCount(usize count) noexcept {
        for (int i = 0; i < MaxSettleTicks && TileCount() != count; ++i) {
            if (!fixture.Tick()) {
                return false;
            }
        }

        return TileCount() == count;
    }

    AttachFixture fixture;
    ObjectHandle main;
    bool ready = false;
};

usize TicksFor(usize tiles) noexcept {
    return (tiles + TilesPerTick - 1) / TilesPerTick;
}

// 셀을 한 번에 모두 올린 navmesh의 tile byte다.
Array<uint8> AtOnceBytes(const SplitLevel& split) noexcept {
    PlayingMap map(split, AtOnceLayer);
    for (usize cell = 0; map.ready && cell < split.cells.Size(); ++cell) {
        map.ready = !AdoptCellOf(map.fixture, split, cell).IsNull();
    }

    return map.ready ? TileBytes(map.Navigation().AgentNavMesh(0))
                     : Array<uint8>(NavigationAllocator());
}

// Walker와 Runner 둘 다의 넓은 바닥 데이터다. 표면도 담는다.
SplitLevel TwoAgentFloor() noexcept {
    AttachFixture source(StringView(WalkerRunnerLayer), WorldKind::Game, nullptr,
                         StringView(SavingLayer));
    if (!source.ready || !source.AddWideFloor() || !source.world->BeginPlay()) {
        return SplitLevel();
    }

    NavLevelDataWriter writer;
    const Box<double> boxes[] = {WideBox};
    NamePool* names = source.world->Objects().Names();
    if (!writer.AddAgent(source.Navigation().AgentNavMesh(0), "Walker", boxes, names, true) ||
        !writer.AddAgent(source.Navigation().AgentNavMesh(1), "Runner", boxes, names, true)) {
        return SplitLevel();
    }

    Result<Array<uint8>> bytes = writer.Finish();
    return bytes ? Split(Move(bytes.Value()), QuadrantChunk) : SplitLevel();
}

// 두 agent의 맵에서 Walker만 켜고 게임을 시작한다.
struct WalkerMap {
    explicit WalkerMap(const SplitLevel& split, const char* layer) noexcept
        : fixture(StringView(layer)) {
        using namespace nav_map_settings_test_support;
        if (!fixture.ready || !fixture.AddWideFloor()) {
            return;
        }

        World& world = *fixture.world;
        const ObjectHandle main = fixture.AdoptMain(split.main.View());
        ready = !main.IsNull() &&
                WriteChoice(world, world.LevelWorldSettings(main), OnlyAgent("Walker")) &&
                world.BeginPlay().IsOk() && !fixture.Navigation().IsAgentEnabled(1);
    }

    // 덮어쓰기로 agent 하나를 더 켜거나 그것만 남긴다.
    bool Switch(StringView agent, NavigationOverridePolicy policy) noexcept {
        using namespace nav_map_settings_test_support;
        return !SpawnOverride(*fixture.world, OnlyAgent(agent), policy).IsNull();
    }

    usize TileCount(usize agent) noexcept {
        return fixture.Navigation().AgentNavMesh(agent).TileCount();
    }

    // 줄이 빌 때까지 Tick한다.
    bool Finish() noexcept {
        for (int i = 0; i < MaxSettleTicks; ++i) {
            if (!fixture.Tick()) {
                return false;
            }

            if (!fixture.Navigation().HasPendingLevelTiles()) {
                return true;
            }
        }

        return false;
    }

    AttachFixture fixture;
    bool ready = false;
};

// 셀 데이터의 마지막 tile에서 Detour 표지를 깬다. 틀은 그대로라 편입할 때는 드러나지 않는다.
bool DamageLastTile(Array<uint8>& cell) noexcept {
    usize at = 0;
    {
        Result<NavLevelData> opened = NavLevelData::Open(cell.View());
        if (!opened || opened.Value().Agents()[0].tiles.IsEmpty()) {
            return false;
        }

        const NavLevelAgent& agent = opened.Value().Agents()[0];
        at = static_cast<usize>(agent.tiles[agent.tiles.Size() - 1].bytes.Data() - cell.Data());
    }

    cell[at] = static_cast<uint8>(cell[at] ^ 0xffu);
    return !NavLevelData::Open(cell.View()) && NavLevelData::OpenFrame(cell.View()).IsOk();
}

// 풀리지 않은 할당을 센다.
class LiveAllocator final : public Allocator {
public:
    explicit LiveAllocator(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    LiveAllocator(const LiveAllocator&) = delete;
    LiveAllocator& operator=(const LiveAllocator&) = delete;

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        Result<void*> made = allocator_.Allocate(bytes, alignment, tag);
        live += made ? 1u : 0u;
        return made;
    }

    Result<void> Deallocate(void* address) noexcept override {
        live -= address != nullptr ? 1u : 0u;
        return allocator_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        allocator_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        allocator_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        allocator_.MarkThreadActive();
    }

    uint32 live = 0;

private:
    Allocator& allocator_;
};

} // namespace

// 상한보다 큰 셀은 데이터 순서대로 Tick마다 상한만큼 붙는다. 다 붙은 navmesh는 한 번에 붙인 것과
// 같은 byte다. 내릴 때도 같은 수씩 떨어진다.
TEST(NavStreamedAttach_SpreadsTilesOverTicks) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    NavigationWorldSubsystem& navigation = map.Navigation();
    const usize cell = split.CellAt(SouthWest);
    REQUIRE(cell < split.cells.Size());
    const usize tiles = split.chunks[cell].tiles.Size();
    REQUIRE(tiles > 2 * TilesPerTick);
    const ObjectHandle level = AdoptCellOf(map.fixture, split, cell);
    REQUIRE(!level.IsNull());
    CHECK(map.TileCount() == 0u);
    CHECK(navigation.HasPendingLevelTiles());
    CHECK(navigation.AttachedLevelCount() == 2u);

    REQUIRE(map.fixture.Tick());
    CHECK(map.TileCount() == TilesPerTick);
    {
        Result<NavLevelData> opened = NavLevelData::Open(split.cells[cell].View());
        REQUIRE(opened);
        const Array<NavLevelTile>& stored = opened.Value().Agents()[0].tiles;
        for (usize i = 0; i < stored.Size(); ++i) {
            CHECK(navigation.IsTileUnloaded(0, stored[i].coord) == (i >= TilesPerTick));
        }
    }

    for (usize tick = 2; tick <= TicksFor(tiles); ++tick) {
        CHECK(navigation.HasPendingLevelTiles());
        REQUIRE(map.fixture.Tick());
        CHECK(map.TileCount() == math::Min(tick * TilesPerTick, tiles));
    }

    CHECK(!navigation.HasPendingLevelTiles());
    CHECK(UnloadedCount(navigation, split) == split.TileCount() - tiles);

    REQUIRE(map.fixture.world->DestroyLevel(level));
    CHECK(navigation.AttachedLevelCount() == 1u);
    CHECK(map.TileCount() == tiles);
    CHECK(!navigation.HasPendingLevelTiles());
    for (usize tick = 1; tick <= TicksFor(tiles); ++tick) {
        REQUIRE(map.fixture.Tick());
        CHECK(map.TileCount() == tiles - math::Min(tick * TilesPerTick, tiles));
    }

    CHECK(UnloadedCount(navigation, split) == split.TileCount());
    for (usize i = 0; i < split.cells.Size(); ++i) {
        REQUIRE(!AdoptCellOf(map.fixture, split, i).IsNull());
    }

    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    CHECK(map.TileCount() == split.TileCount());
    CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)), AtOnceBytes(split)));
    CHECK(navigation.BuildCount() == 0u);
}

// 상한은 셀마다가 아니라 Tick 하나의 합이다. 먼저 온 셀이 끝난 Tick의 나머지는 다음 셀이 쓴다.
TEST(NavStreamedAttach_CellsShareTheLimit) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    const usize first = split.CellAt(SouthWest);
    const usize second = split.CellAt(NorthEast);
    REQUIRE(!AdoptCellOf(map.fixture, split, first).IsNull());
    REQUIRE(!AdoptCellOf(map.fixture, split, second).IsNull());
    const usize firstTiles = split.chunks[first].tiles.Size();
    const usize total = firstTiles + split.chunks[second].tiles.Size();
    for (usize tick = 1; tick <= TicksFor(total); ++tick) {
        CHECK(map.Navigation().HasPendingLevelTiles());
        REQUIRE(map.fixture.Tick());
        const usize attached = math::Min(tick * TilesPerTick, total);
        CHECK(map.TileCount() == attached);
        // 첫 셀이 끝나기 전에는 둘째 셀의 tile이 없다.
        if (attached <= firstTiles) {
            CHECK(!HasFloorAt(map.Navigation(), NorthEast));
        } else {
            CHECK(HasFloorAt(map.Navigation(), SouthWest));
        }
    }

    CHECK(!map.Navigation().HasPendingLevelTiles());
    CHECK(HasFloorAt(map.Navigation(), NorthEast));
}

// agent마다의 tile도 같은 상한을 나눠 쓴다. 앞 agent가 끝난 뒤 다음 agent를 붙인다.
TEST(NavStreamedAttach_AgentsShareTheLimit) {
    const SplitLevel split = TwoAgentFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedWalkerRunnerLayer);
    REQUIRE(map.ready);
    NavigationWorldSubsystem& navigation = map.Navigation();
    const usize cell = split.CellAt(SouthWest);
    usize walker = 0;
    usize runner = 0;
    {
        Result<NavLevelData> opened = NavLevelData::Open(split.cells[cell].View());
        REQUIRE(opened);
        REQUIRE(opened.Value().Agents().Size() == 2u);
        walker = opened.Value().Agents()[0].tiles.Size();
        runner = opened.Value().Agents()[1].tiles.Size();
    }

    const ObjectHandle level = AdoptCellOf(map.fixture, split, cell);
    REQUIRE(!level.IsNull());
    const usize total = walker + runner;
    for (usize tick = 1; tick <= TicksFor(total); ++tick) {
        REQUIRE(map.fixture.Tick());
        const usize attached = math::Min(tick * TilesPerTick, total);
        CHECK(navigation.AgentNavMesh(0).TileCount() == math::Min(attached, walker));
        CHECK(navigation.AgentNavMesh(1).TileCount() == attached - math::Min(attached, walker));
    }

    CHECK(!navigation.HasPendingLevelTiles());
    REQUIRE(map.fixture.world->DestroyLevel(level));
    for (usize tick = 1; tick <= TicksFor(total); ++tick) {
        REQUIRE(map.fixture.Tick());
    }

    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(navigation.AgentNavMesh(1).TileCount() == 0u);
}

// 아직 붙지 않은 좌표에 닿는 경로는 셀이 World에 있어도 needsStreaming이다. 다 붙으면 아니다.
TEST(NavStreamedAttach_PathsReportTilesInTheQueue) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    NavigationSystem& queries = *map.fixture.world->GetNavigationSystem();
    for (usize cell = 0; cell < split.cells.Size(); ++cell) {
        REQUIRE(!AdoptCellOf(map.fixture, split, cell).IsNull());
    }

    REQUIRE(map.fixture.Tick());
    CHECK(queries.HasPendingLevelTiles());
    const NavPathResult during = queries.FindPath(PathQuery(SouthWest, NorthEast));
    CHECK((during.result != NavQueryResult::Success || during.partial));
    CHECK(during.needsStreaming);

    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    CHECK(!queries.HasPendingLevelTiles());
    const NavPathResult after = queries.FindPath(PathQuery(SouthWest, NorthEast));
    CHECK(after.result == NavQueryResult::Success);
    CHECK(!after.partial);
    CHECK(!after.needsStreaming);
}

// 게임 시작 전의 셀은 편입 안에서, 막고 기다리는 스트리밍은 그 끝에서 모두 붙인다. 떼기도 끝낸다.
TEST(NavStreamedAttach_FinishesWhenTheGameWaits) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    AttachFixture fixture{StringView(LimitedLayer)};
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!fixture.AdoptMain(split.main.View()).IsNull());
    const usize early = split.CellAt(SouthWest);
    const ObjectHandle first = AdoptCellOf(fixture, split, early);
    REQUIRE(!first.IsNull());
    CHECK(!navigation.HasPendingLevelTiles());
    const usize earlyTiles = split.chunks[early].tiles.Size();
    CHECK(navigation.AgentNavMesh(0).TileCount() == earlyTiles);

    REQUIRE(fixture.world->BeginPlay());
    const usize late = split.CellAt(NorthEast);
    REQUIRE(!AdoptCellOf(fixture, split, late).IsNull());
    REQUIRE(fixture.world->DestroyLevel(first));
    CHECK(navigation.HasPendingLevelTiles());
    CHECK(navigation.AgentNavMesh(0).TileCount() == earlyTiles);
    REQUIRE(fixture.world->BlockTillStreamed(StreamingBlockScope::SlowCells));
    CHECK(!navigation.HasPendingLevelTiles());
    const usize lateTiles = split.chunks[late].tiles.Size();
    CHECK(navigation.AgentNavMesh(0).TileCount() == lateTiles);
    CHECK(UnloadedCount(navigation, split) == split.TileCount() - lateTiles);
    CHECK(HasFloorAt(navigation, NorthEast));
    CHECK(!HasFloorAt(navigation, SouthWest));
}

// 새 주 데이터가 오면 앞 맵의 붙이기는 버리고 떼기는 바로 끝낸다.
TEST(NavStreamedAttach_NewMapEmptiesTheQueue) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    NavigationWorldSubsystem& navigation = map.Navigation();
    const ObjectHandle leaving = AdoptCellOf(map.fixture, split, split.CellAt(SouthWest));
    REQUIRE(!leaving.IsNull());
    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    REQUIRE(map.fixture.world->DestroyLevel(leaving));
    const ObjectHandle arriving = AdoptCellOf(map.fixture, split, split.CellAt(NorthEast));
    REQUIRE(!arriving.IsNull());
    CHECK(navigation.HasPendingLevelTiles());
    CHECK(map.TileCount() > 0u);

    REQUIRE(map.fixture.world->DestroyLevel(map.main));
    REQUIRE(map.fixture.world->Settle());
    REQUIRE(!map.fixture.AdoptMain(split.main.View()).IsNull());
    CHECK(!navigation.HasPendingLevelTiles());
    CHECK(map.TileCount() == 0u);
    CHECK(navigation.AttachedLevelCount() == 1u);
    CHECK(UnloadedCount(navigation, split) == split.TileCount());

    // 앞 맵의 셀이 내려가도 새 맵의 셀은 그대로 붙는다.
    const usize cell = split.CellAt(NorthWest);
    REQUIRE(!AdoptCellOf(map.fixture, split, cell).IsNull());
    REQUIRE(map.fixture.world->DestroyLevel(arriving));
    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    CHECK(map.TileCount() == split.chunks[cell].tiles.Size());
}

// 붙이는 중에 내린 셀은 남은 tile을 붙이지 않고 붙인 것만 뗀다. Level이 World에서 사라진 뒤에도
// 떼기가 끝난다.
TEST(NavStreamedAttach_CellLeavesWhileAttaching) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    NavigationWorldSubsystem& navigation = map.Navigation();
    const ObjectHandle level = AdoptCellOf(map.fixture, split, split.CellAt(SouthWest));
    REQUIRE(!level.IsNull());
    REQUIRE(map.fixture.Tick());
    REQUIRE(map.fixture.Tick());
    REQUIRE(map.TileCount() == 2 * TilesPerTick);

    REQUIRE(map.fixture.world->DestroyLevel(level));
    CHECK(!navigation.HasPendingLevelTiles());
    CHECK(navigation.AttachedLevelCount() == 1u);
    REQUIRE(map.fixture.world->Settle());
    REQUIRE(!map.fixture.world->HasLevel(level));
    CHECK(map.TileCount() == 2 * TilesPerTick);
    REQUIRE(map.fixture.Tick());
    CHECK(map.TileCount() == TilesPerTick);
    REQUIRE(map.fixture.Tick());
    CHECK(map.TileCount() == 0u);
    CHECK(UnloadedCount(navigation, split) == split.TileCount());
}

// 떼는 중에 같은 셀을 다시 올리면 떼기가 끝난 뒤 붙는다. 끝은 한 번에 올린 것과 같다.
TEST(NavStreamedAttach_CellReturnsWhileDetaching) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    const usize cell = split.CellAt(SouthWest);
    const usize tiles = split.chunks[cell].tiles.Size();
    const ObjectHandle level = AdoptCellOf(map.fixture, split, cell);
    REQUIRE(!level.IsNull());
    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    const Array<uint8> attached = TileBytes(map.Navigation().AgentNavMesh(0));
    REQUIRE(map.fixture.world->DestroyLevel(level));
    REQUIRE(map.fixture.Tick());
    REQUIRE(map.TileCount() == tiles - TilesPerTick);

    REQUIRE(!AdoptCellOf(map.fixture, split, cell).IsNull());
    CHECK(map.Navigation().HasPendingLevelTiles());
    const int ticks = map.TickUntilAttached();
    // 남은 떼기와 붙이기가 한 줄이다.
    CHECK(static_cast<usize>(ticks) == TicksFor(tiles - TilesPerTick + tiles));
    CHECK(map.TileCount() == tiles);
    CHECK(SameBytes(TileBytes(map.Navigation().AgentNavMesh(0)), attached));
    CHECK(UnloadedCount(map.Navigation(), split) == split.TileCount() - tiles);
}

// 떼는 중인 셀의 좌표에 레벨 인스턴스가 붙으면 인스턴스의 tile이 남는다. 인스턴스가 내려가면
// 미상주로 돌아간다.
TEST(NavStreamedAttach_InstanceCoversDetachingCell) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    const ObjectHandle level = AdoptCellOf(map.fixture, split, split.CellAt(SouthWest));
    REQUIRE(!level.IsNull());
    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    REQUIRE(map.fixture.world->DestroyLevel(level));
    REQUIRE(map.fixture.Tick());

    const ObjectHandle instance = map.fixture.AdoptLevel(split.whole.View());
    REQUIRE(!instance.IsNull());
    CHECK(map.TileCount() == split.TileCount());
    for (usize tick = 0; tick < TicksFor(split.TileCount()); ++tick) {
        REQUIRE(map.fixture.Tick());
        CHECK(map.TileCount() == split.TileCount());
    }

    CHECK(UnloadedCount(map.Navigation(), split) == 0u);
    CHECK(SameBytes(TileBytes(map.Navigation().AgentNavMesh(0)), AtOnceBytes(split)));
    REQUIRE(map.fixture.world->DestroyLevel(instance));
    CHECK(map.TileCount() == 0u);
    CHECK(UnloadedCount(map.Navigation(), split) == split.TileCount());
}

// 셀이 붙는 동안 나중에 편입한 레벨 인스턴스가 먼저 붙어도 인스턴스의 tile이 보인다. 상한과
// 상관없이 끝이 같다. 인스턴스가 내려가면 셀의 tile이 나온다.
TEST(NavStreamedAttach_LaterInstanceStaysOnTop) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    // 셀과 구분되게 가운데를 비운 바닥이다.
    const SplitLevel holed = HoledFloor();
    REQUIRE(holed.ready);
    const usize cell = split.CellAt(CenterPoint);
    REQUIRE(cell < split.cells.Size());
    const usize cellTiles = split.chunks[cell].tiles.Size();
    Array<uint8> results[] = {Array<uint8>(NavigationAllocator()),
                              Array<uint8>(NavigationAllocator())};
    const char* const layers[] = {AtOnceLayer, LimitedLayer};
    for (usize i = 0; i < 2; ++i) {
        PlayingMap map(split, layers[i]);
        REQUIRE(map.ready);
        NavigationWorldSubsystem& navigation = map.Navigation();
        const ObjectHandle level = AdoptCellOf(map.fixture, split, cell);
        REQUIRE(!level.IsNull());
        REQUIRE(map.fixture.Tick());
        const ObjectHandle instance = map.fixture.AdoptLevel(holed.whole.View());
        REQUIRE(!instance.IsNull());
        CHECK(navigation.HasPendingLevelTiles() == (layers[i] == LimitedLayer));
        REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
        // 인스턴스가 비워 둔 좌표에만 셀의 tile이 보인다.
        CHECK(HasFloorAt(navigation, RingPoint));
        CHECK(HasFloorAt(navigation, CenterPoint));
        results[i] = TileBytes(navigation.AgentNavMesh(0));
        REQUIRE(!results[i].IsEmpty());

        REQUIRE(map.fixture.world->DestroyLevel(instance));
        REQUIRE(map.TickUntilCount(cellTiles));
        CHECK(HasFloorAt(navigation, CenterPoint));
        CHECK(UnloadedCount(navigation, split) == split.TileCount() - cellTiles);
        REQUIRE(map.fixture.world->DestroyLevel(level));
        REQUIRE(map.TickUntilCount(0));
        CHECK(UnloadedCount(navigation, split) == split.TileCount());
    }

    CHECK(SameBytes(results[0], results[1]));
}

// 내려가는 셀의 tile은 떼기 전에 다시 짓지 않는다. 그 셀의 바닥이 이미 빠져 구멍만 나기 때문이다.
TEST(NavStreamedAttach_DetachingCellIsNotRebuilt) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedModifiersOnlyLayer);
    REQUIRE(map.ready);
    NavigationWorldSubsystem& navigation = map.Navigation();
    const usize cell = split.CellAt(LastTilePoint);
    REQUIRE(cell == split.CellAt(SouthWest));
    const ObjectHandle level = AdoptCellOf(map.fixture, split, cell);
    REQUIRE(!level.IsNull());
    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    // 셀이 가진 구멍이다. 셀이 내려가면 그 해제 통지가 바뀐 좌표를 다시 쌓는다.
    REQUIRE(!map.fixture.AddHole(LastTilePoint, level).IsNull());
    REQUIRE(SettleTiles(map.fixture));
    REQUIRE(!HasFloorAt(navigation, LastTilePoint));
    const uint64 rebuilt = navigation.TileRebuildCount();
    const usize tiles = map.TileCount();
    REQUIRE(tiles > 2 * TilesPerTick);

    REQUIRE(map.fixture.world->DestroyLevel(level));
    REQUIRE(map.fixture.world->Settle());
    REQUIRE(map.fixture.Tick());
    CHECK(map.TileCount() == tiles - TilesPerTick);
    REQUIRE(map.TickUntilCount(0));
    REQUIRE(SettleTiles(map.fixture));
    CHECK(navigation.TileRebuildCount() == rebuilt);
    CHECK(map.TileCount() == 0u);
    CHECK(UnloadedCount(navigation, split) == split.TileCount());
}

// 붙이는 중에 주 Level이 내려가면 남은 tile은 버린다. 붙인 tile은 셀이 내려갈 때 떨어진다.
TEST(NavStreamedAttach_MainLeavesWhileAttaching) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    NavigationWorldSubsystem& navigation = map.Navigation();
    const ObjectHandle level = AdoptCellOf(map.fixture, split, split.CellAt(SouthWest));
    REQUIRE(!level.IsNull());
    REQUIRE(map.fixture.Tick());
    REQUIRE(map.fixture.world->DestroyLevel(map.main));
    REQUIRE(map.fixture.Tick());
    CHECK(!navigation.HasPendingLevelTiles());
    CHECK(map.TileCount() == TilesPerTick);
    CHECK(UnloadedCount(navigation, split) == 0u);
    REQUIRE(map.fixture.world->DestroyLevel(level));
    REQUIRE(map.TickUntilCount(0));
    CHECK(UnloadedCount(navigation, split) == 0u);
    CHECK(navigation.AttachedLevelCount() == 0u);
}

// 뒤쪽 tile의 손상은 붙일 차례에 드러난다. 한 번 알리고 셀을 모두 버린다. 한 번에 붙여도 끝이 같다.
TEST(NavOverride_SwitchesAgentsWhileCellsAttach) {
    const SplitLevel split = TwoAgentFloor();
    REQUIRE(split.cells.Size() == QuadrantCount);
    const usize cell = split.CellAt(SouthWest);
    REQUIRE(cell < split.cells.Size());
    // 처음부터 둘 다 켜고 한 번에 붙인 결과다.
    Array<uint8> expected[2] = {Array<uint8>(NavigationAllocator()),
                                Array<uint8>(NavigationAllocator())};
    {
        PlayingMap map(split, WalkerRunnerLayer);
        REQUIRE(map.ready);
        REQUIRE(!AdoptCellOf(map.fixture, split, cell).IsNull());
        for (usize agent = 0; agent < 2; ++agent) {
            expected[agent] = TileBytes(map.Navigation().AgentNavMesh(agent));
            REQUIRE(!expected[agent].IsEmpty());
        }
    }

    auto same = [&](WalkerMap& map, usize agent) noexcept {
        const Array<uint8> bytes = TileBytes(map.fixture.Navigation().AgentNavMesh(agent));
        return bytes.Size() == expected[agent].Size() &&
               memcmp(bytes.Data(), expected[agent].Data(), bytes.Size()) == 0;
    };

    {
        // Walker의 tile이 붙는 중에 Runner를 켠다.
        WalkerMap map(split, LimitedWalkerRunnerLayer);
        REQUIRE(map.ready);
        const ObjectHandle level = AdoptCellOf(map.fixture, split, cell);
        REQUIRE(!level.IsNull());
        REQUIRE(map.fixture.Tick());
        REQUIRE(map.fixture.Navigation().HasPendingLevelTiles());
        REQUIRE(map.Switch("Runner", NavigationOverridePolicy::Append));
        REQUIRE(map.Finish());
        CHECK(same(map, 0));
        CHECK(same(map, 1));
        REQUIRE(map.fixture.world->DestroyLevel(level));
        for (int i = 0; i < MaxSettleTicks && map.TileCount(0) + map.TileCount(1) != 0u; ++i) {
            REQUIRE(map.fixture.Tick());
        }

        CHECK(map.TileCount(0) == 0u);
        CHECK(map.TileCount(1) == 0u);
    }

    {
        // Walker의 tile이 붙는 중에 Walker를 끄고 Runner를 켠다. 그 뒤 온 셀도 Runner만 붙는다.
        WalkerMap map(split, LimitedWalkerRunnerLayer);
        REQUIRE(map.ready);
        REQUIRE(!AdoptCellOf(map.fixture, split, cell).IsNull());
        REQUIRE(map.fixture.Tick());
        REQUIRE(map.fixture.Navigation().HasPendingLevelTiles());
        REQUIRE(map.Switch("Runner", NavigationOverridePolicy::Override));
        REQUIRE(map.Finish());
        CHECK(!map.fixture.Navigation().AgentNavMesh(0).IsValid());
        CHECK(same(map, 1));
        const usize tiles = map.TileCount(1);
        REQUIRE(!AdoptCellOf(map.fixture, split, split.CellAt(NorthEast)).IsNull());
        REQUIRE(map.Finish());
        CHECK(!map.fixture.Navigation().AgentNavMesh(0).IsValid());
        CHECK(map.TileCount(1) > tiles);
    }

    {
        // 내려가는 셀의 tile을 떼는 중에 켜면, 그 셀은 새 agent에 붙지 않는다.
        WalkerMap map(split, LimitedWalkerRunnerLayer);
        REQUIRE(map.ready);
        const ObjectHandle level = AdoptCellOf(map.fixture, split, cell);
        REQUIRE(!level.IsNull());
        REQUIRE(map.Finish());
        REQUIRE(map.fixture.world->DestroyLevel(level));
        REQUIRE(map.fixture.Tick());
        REQUIRE(map.TileCount(0) != 0u);
        REQUIRE(map.Switch("Runner", NavigationOverridePolicy::Append));
        for (int i = 0; i < MaxSettleTicks && map.TileCount(0) != 0u; ++i) {
            REQUIRE(map.fixture.Tick());
        }

        CHECK(map.TileCount(0) == 0u);
        CHECK(map.TileCount(1) == 0u);
    }
}

TEST(NavOverride_LaterCellsSeeEarlierModifiers) {
    // agent를 켜기 전에 놓은 구멍은, 켠 뒤에 올라온 셀의 저장한 tile에도 있다.
    const SplitLevel split = TwoAgentFloor();
    REQUIRE(split.cells.Size() == QuadrantCount);
    WalkerMap map(split, LimitedWalkerRunnerModifiersLayer);
    REQUIRE(map.ready);
    REQUIRE(!map.fixture.AddHole(SouthWest).IsNull());
    REQUIRE(SettleTiles(map.fixture));
    REQUIRE(map.Switch("Runner", NavigationOverridePolicy::Append));
    REQUIRE(map.fixture.Tick());
    REQUIRE(SettleTiles(map.fixture));
    REQUIRE(!AdoptCellOf(map.fixture, split, split.CellAt(SouthWest)).IsNull());
    REQUIRE(map.Finish());
    REQUIRE(SettleTiles(map.fixture));
    for (usize agent = 0; agent < 2; ++agent) {
        NavMesh& navMesh = map.fixture.Navigation().AgentNavMesh(agent);
        CHECK(!navMesh.ProjectPoint(SouthWest, PointExtent));
        CHECK(navMesh.ProjectPoint(LastTilePoint, PointExtent));
    }
}

TEST(NavStreamedAttach_DamagedTileDropsTheCell) {
    SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    const usize broken = split.CellAt(SouthWest);
    const usize intact = split.CellAt(NorthEast);
    REQUIRE(DamageLastTile(split.cells[broken]));
    for (const char* layer : {LimitedLayer, AtOnceLayer}) {
        CapturedWarnings warnings("Navigation data of");
        CapturedWarnings damage("has a damaged tile");
        REQUIRE(warnings.ready && damage.ready);
        PlayingMap map(split, layer);
        REQUIRE(map.ready);
        NavigationWorldSubsystem& navigation = map.Navigation();
        const usize intactTiles = split.chunks[intact].tiles.Size();
        {
            LogInstallScope installed(damage.logs);
            const ObjectHandle level = AdoptCellOf(map.fixture, split, broken);
            REQUIRE(!level.IsNull());
            REQUIRE(!AdoptCellOf(map.fixture, split, intact).IsNull());
            REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
            REQUIRE(map.TickUntilCount(intactTiles));
            CHECK(damage.Count() == 1u);
            CHECK(navigation.AttachedLevelCount() == 2u);
            CHECK(!HasFloorAt(navigation, SouthWest));
            CHECK(HasFloorAt(navigation, NorthEast));
            CHECK(UnloadedCount(navigation, split) == split.TileCount() - intactTiles);
        }

        // 버린 셀이 내려가도 할 일이 없다.
        LogInstallScope installed(warnings.logs);
        REQUIRE(map.fixture.Tick());
        CHECK(map.TileCount() == intactTiles);
        CHECK(warnings.Count() == 0u);
    }
}

// 주 데이터가 적지 않은 좌표가 뒤쪽에 있어도 같다. 앞쪽 tile이 붙은 뒤 드러나면 붙인 것도 뗀다.
TEST(NavStreamedAttach_UnlistedTileDropsTheCell) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    // 남쪽 끝 줄이 빠진 맵이다. 남서 셀에서 나중에 붙는 줄을 모른다.
    const Box<double> knownBox = Bounds(-3500.0, -1300.0, -300.0, 3500.0, 3500.0, 300.0);
    const SplitLevel known =
        Split(LevelData(knownBox, [](AttachFixture& f) noexcept { return f.AddWideFloor(); }),
              QuadrantChunk);
    REQUIRE(known.ready);
    const usize cell = split.CellAt(SouthWest);
    CapturedWarnings warnings("that the main level does not list");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    PlayingMap map(known, LimitedLayer);
    REQUIRE(map.ready);
    REQUIRE(!AdoptCellOf(map.fixture, split, cell).IsNull());
    REQUIRE(map.fixture.Tick());
    CHECK(map.TileCount() == TilesPerTick);
    CHECK(warnings.Count() == 0u);
    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    REQUIRE(map.TickUntilCount(0));
    CHECK(warnings.Count() == 1u);
    CHECK(map.Navigation().AttachedLevelCount() == 1u);
    CHECK(UnloadedCount(map.Navigation(), known) == known.TileCount());
}

// 줄에 있는 동안 생긴 구멍은 그 자리의 tile이 붙은 뒤 반영된다. 셀을 다시 올려도 남는다.
TEST(NavStreamedAttach_ChangeWhileQueuedIsRebuilt) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedModifiersOnlyLayer);
    REQUIRE(map.ready);
    NavigationWorldSubsystem& navigation = map.Navigation();
    const usize cell = split.CellAt(SouthWest);
    const ObjectHandle level = AdoptCellOf(map.fixture, split, cell);
    REQUIRE(!level.IsNull());
    REQUIRE(!map.fixture.AddHole(SouthWest).IsNull());
    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    REQUIRE(SettleTiles(map.fixture));
    CHECK(map.TileCount() > 0u);
    CHECK(!HasFloorAt(navigation, SouthWest));

    REQUIRE(map.fixture.world->DestroyLevel(level));
    REQUIRE(map.TickUntilCount(0));
    CHECK(UnloadedCount(navigation, split) == split.TileCount());
    REQUIRE(!AdoptCellOf(map.fixture, split, cell).IsNull());
    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    REQUIRE(SettleTiles(map.fixture));
    CHECK(!HasFloorAt(navigation, SouthWest));
}

// 넘겨받은 byte는 다 붙거나 셀이 내려가면 놓는다. 가리키는 byte는 셀이 내려간 뒤 읽지 않는다.
TEST(NavStreamedAttach_ReleasesTheData) {
    SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    const usize cell = split.CellAt(SouthWest);
    SystemAllocator system;
    LiveAllocator counted(system);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    for (const bool leaves : {false, true}) {
        Array<uint8> owned(counted);
        REQUIRE(owned.TryAppend(split.cells[cell].View()));
        const ObjectHandle level = map.fixture.AdoptCellData(LevelNavigationData::Own(Move(owned)),
                                                             static_cast<int32>(cell), true);
        REQUIRE(!level.IsNull());
        REQUIRE(map.fixture.Tick());
        CHECK(map.TileCount() == TilesPerTick);
        CHECK(counted.live == 1u);
        if (!leaves) {
            REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
            CHECK(map.TileCount() == split.chunks[cell].tiles.Size());
            CHECK(counted.live == 0u);
        }

        REQUIRE(map.fixture.world->DestroyLevel(level));
        CHECK(counted.live == 0u);
        REQUIRE(map.TickUntilCount(0));
    }

    CapturedWarnings warnings("Navigation data of");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    const ObjectHandle level = AdoptCellOf(map.fixture, split, cell);
    REQUIRE(!level.IsNull());
    REQUIRE(map.fixture.Tick());
    REQUIRE(map.TileCount() == TilesPerTick);
    REQUIRE(map.fixture.world->DestroyLevel(level));
    memset(split.cells[cell].Data(), ScribbleByte, split.cells[cell].Size());
    REQUIRE(map.fixture.Tick());
    CHECK(map.TileCount() == 0u);
    CHECK(UnloadedCount(map.Navigation(), split) == split.TileCount());
    CHECK(warnings.Count() == 0u);
}

// 붙이고 떼는 도중에 World가 끝나면 줄을 버린다.
TEST(NavStreamedAttach_WorldEndsWithWorkInTheQueue) {
    const SplitLevel split = WideFloor();
    REQUIRE(split.ready);
    PlayingMap map(split, LimitedLayer);
    REQUIRE(map.ready);
    const ObjectHandle leaving = AdoptCellOf(map.fixture, split, split.CellAt(SouthWest));
    REQUIRE(!leaving.IsNull());
    REQUIRE(map.TickUntilAttached() < MaxSettleTicks);
    REQUIRE(map.fixture.world->DestroyLevel(leaving));
    REQUIRE(!AdoptCellOf(map.fixture, split, split.CellAt(NorthEast)).IsNull());
    REQUIRE(map.fixture.Tick());
    REQUIRE(map.fixture.world->GetNavigationSystem()->HasPendingLevelTiles());
    REQUIRE(map.fixture.world->Shutdown());
}

} // namespace rocks::test::nav_streamed_attach_tests_file
