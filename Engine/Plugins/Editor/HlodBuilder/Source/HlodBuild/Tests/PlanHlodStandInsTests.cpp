#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <HlodBuild/HlodCollectedSources.h>
#include <HlodBuild/PlanHlodStandIns.h>
#include <LevelAssets/LevelHlodData.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Streaming/WorldStreamingSettings.h>

// 굽기 전에 모든 단계의 대신을 정하는 시험이다(Docs/Design/Hlod 3.3절).
using namespace rocks;
namespace plan_hlod_stand_ins_tests_file {

namespace {

constexpr AssetId NearLayer{Guid{0x504c, 1}};
constexpr AssetId FarLayer{Guid{0x504c, 2}};
constexpr AssetId OtherLayer{Guid{0x504c, 3}};
constexpr Guid FirstCell{0x4345, 1};
constexpr Guid SecondCell{0x4345, 2};
constexpr Guid EmptyCell{0x4345, 3};
constexpr int32 CellSize = 12800;
constexpr int32 LoadingRange = 25600;
constexpr uint64 MaxAllocationFailures = 2000;

struct PlanFixture {
    PlanFixture() noexcept
        : names(allocator), settings(allocator), owners(allocator), collected(allocator),
          plan(allocator) {
        settings.mainGrid.cellSize = CellSize;
        settings.mainGrid.loadingRange = LoadingRange;
        // 차례가 뒤섞여 있어도 표는 정렬된다.
        ready = names.Initialize().IsOk() && AddCell(SecondCell, 1) && AddCell(EmptyCell, 1) &&
                AddCell(FirstCell, 2);
    }

    ~PlanFixture() {
        plan = HlodStandInPlan(allocator);
        CHECK(names.Shutdown().IsOk());
    }

    bool AddCell(const Guid& id, uint32 rows) noexcept {
        LevelStreamingCell cell(allocator);
        cell.id = id;
        cell.rowCount = rows;
        return cell.name.TryAssign("Cell") && owners.cells.TryPushBack(Move(cell));
    }

    // owners의 cell번 셀에서 x에 있는 한 변 100cm 상자를 모은다.
    bool AddSource(uint32 cell, AssetId layer, double x) noexcept {
        HlodCellSources sources(allocator);
        sources.cell = cell;
        sources.layer = layer;
        HlodSource source(allocator);
        source.bounds = Box<double>(Vec3d(x, 0.0, 0.0), Vec3d(x + 100.0, 100.0, 100.0));
        return sources.sources.TryPushBack(Move(source)) &&
               collected.cells.TryPushBack(Move(sources));
    }

    Result<void> Plan(std::initializer_list<HlodLayerParent> layers,
                      HlodStandInPlan& out) noexcept {
        return PlanHlodStandIns(settings, names, owners, collected,
                                Span<const HlodLayerParent>(layers.begin(), layers.size()), out);
    }

    SystemAllocator allocator;
    NamePool names;
    WorldStreamingSettings settings;
    LevelStreamingOwners owners;
    HlodCollectedSources collected;
    HlodStandInPlan plan;
    bool ready = false;
};

} // namespace

TEST(PlanHlodStandIns_ParentsStandInForTheStageBefore) {
    PlanFixture fixture;
    REQUIRE(fixture.ready && fixture.AddSource(0, NearLayer, 500.0) &&
            fixture.AddSource(2, NearLayer, 100.0));
    REQUIRE(fixture.Plan({{NearLayer, FarLayer}, {FarLayer, AssetId{}}}, fixture.plan));
    const HlodDataValues& data = fixture.plan.data;
    REQUIRE(fixture.plan.problem == HlodGridProblem::None);
    REQUIRE(data.grids.Size() == 2 && data.actors.Size() == 3);
    REQUIRE(fixture.plan.standIns.Size() == 3);
    // 단계 0은 셀 id 순이다.
    CHECK(data.actors[0].sourceCell == FirstCell && data.actors[1].sourceCell == SecondCell);
    CHECK(fixture.plan.standIns[0].collected == 1 && fixture.plan.standIns[1].collected == 0);
    CHECK(fixture.plan.standIns[0].visibleDistance == LoadingRange);
    CHECK(data.actors[0].entity == HlodActorEntityId(NearLayer, FirstCell));

    // 가까운 두 대신이 한 셀에 들어 먼 대신 하나가 된다.
    const HlodActorRecord& far = data.actors[2];
    CHECK(far.stage == 1 && far.layer.asset == FarLayer);
    CHECK(data.grids[far.grid].stage == 1);
    CHECK(far.boundsMin.x == 100.0 && far.boundsMax.x == 600.0);
    CHECK(fixture.plan.standIns[2].sources.Size() == 2);
    CHECK(fixture.plan.standIns[2].visibleDistance == data.grids[0].grid.loadingRange);

    // 대신이 없는 셀도 적고, 단계 1의 소스는 단계 0의 셀이다.
    REQUIRE(data.cells.Size() == 4);
    CHECK(data.cells[0].cell == FirstCell && data.cells[1].cell == SecondCell);
    CHECK(data.cells[2].cell == EmptyCell && data.cells[2].stage == 0);
    CHECK(data.cells[3].stage == 1 && data.cells[3].cell == far.sourceCell);
}

TEST(PlanHlodStandIns_LayersOfACellStayApart) {
    PlanFixture fixture;
    REQUIRE(fixture.ready && fixture.AddSource(0, NearLayer, 100.0) &&
            fixture.AddSource(0, OtherLayer, 300.0));
    // 부모가 같으면 다음 단계에서 만나고, 부모가 없는 층은 거기서 끝난다.
    REQUIRE(fixture.Plan({{NearLayer, FarLayer}, {OtherLayer, FarLayer}, {FarLayer, AssetId{}}},
                         fixture.plan));
    REQUIRE(fixture.plan.standIns.Size() == 3);
    CHECK(fixture.plan.standIns[2].sources.Size() == 2);
    REQUIRE(fixture.Plan({{NearLayer, FarLayer}, {OtherLayer, AssetId{}}, {FarLayer, AssetId{}}},
                         fixture.plan));
    REQUIRE(fixture.plan.standIns.Size() == 3);
    REQUIRE(fixture.plan.standIns[2].sources.Size() == 1);
    CHECK(fixture.plan.data.actors[fixture.plan.standIns[2].sources[0]].layer.asset == NearLayer);
}

TEST(PlanHlodStandIns_AlwaysLoadedResultsNeedNoParent) {
    PlanFixture fixture;
    REQUIRE(fixture.ready && fixture.AddSource(0, NearLayer, 100.0));
    HlodGridSettings grid(fixture.allocator);
    grid.spatiallyLoaded = false;
    SoftObjectRef<Object> layer(fixture.allocator);
    auto name = fixture.names.TryIntern("Always");
    REQUIRE(name && layer.TryAssign(NearLayer, "") && grid.layers.TryPushBack(Move(layer)));
    grid.name = name.Value();
    REQUIRE(fixture.settings.hlodGrids.TryPushBack(Move(grid)));
    REQUIRE(fixture.Plan({{NearLayer, FarLayer}, {FarLayer, AssetId{}}}, fixture.plan));
    CHECK(fixture.plan.standIns.Size() == 1);
    REQUIRE(fixture.plan.unusedParents.Size() == 1);
    CHECK(fixture.plan.unusedParents[0] == NearLayer);
}

TEST(PlanHlodStandIns_Errors) {
    PlanFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Plan({}, fixture.plan));
    CHECK(fixture.plan.standIns.IsEmpty() && fixture.plan.data.cells.Size() == 3);
    REQUIRE(fixture.AddSource(0, NearLayer, 100.0));
    auto unknown = fixture.Plan({}, fixture.plan);
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
    // 자기가 부모인 층은 끝나지 않는다.
    auto endless = fixture.Plan({{NearLayer, NearLayer}}, fixture.plan);
    CHECK(!endless && endless.Error() == ErrorCode::CapacityExceeded);
}

TEST(PlanHlodStandIns_AllocationFailures) {
    PlanFixture fixture;
    REQUIRE(fixture.ready && fixture.AddSource(0, NearLayer, 500.0) &&
            fixture.AddSource(2, NearLayer, 100.0));
    bool succeeded = false;
    for (uint64 attempt = 0; attempt < MaxAllocationFailures && !succeeded; ++attempt) {
        test::NFailAllocator failing(fixture.allocator);
        HlodStandInPlan plan(failing);
        failing.FailOnAttempt(attempt);
        auto planned = fixture.Plan({{NearLayer, FarLayer}, {FarLayer, AssetId{}}}, plan);
        succeeded = planned.IsOk();
        CHECK(succeeded || planned.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(succeeded);
}

} // namespace plan_hlod_stand_ins_tests_file
