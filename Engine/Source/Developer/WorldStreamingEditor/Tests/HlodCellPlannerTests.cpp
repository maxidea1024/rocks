#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/LevelHlodData.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <WorldStreamingEditor/HlodCellPlanner.h>
#include <WorldStreamingEditor/StreamingCellId.h>
#include <WorldStreamingEditor/StreamingPartition.h>

// HLOD 셀 나누기 시험이다(Docs/Design/Hlod 5.1절): 단계마다의 셀과 소스 번호, 없어진 셀을 대신하던
// Actor와 그 뒤 단계가 빠지는 것, 늘 읽는 격자, 층, 오류와 할당 실패.
using namespace rocks;
namespace hlod_cell_planner_tests_file {

namespace {

constexpr AssetId LayerAsset{Guid{0x4c41, 1}};
constexpr AssetId NightLayer{Guid{0x4e49, 1}};
constexpr Guid FirstCell{0x4345, 1};
constexpr Guid SecondCell{0x4345, 2};
constexpr Guid MissingCell{0x4345, 9};
constexpr uint64 MaxAllocationFailures = 400;

struct PlannerFixture {
    PlannerFixture() noexcept
        : names(allocator), settings(allocator), grids(allocator), actors(allocator),
          plan(allocator) {
        ready = names.Initialize().IsOk();
    }

    ~PlannerFixture() {
        CHECK(names.Shutdown().IsOk());
    }

    bool AddGrid(StringView name, uint8 stage, int32 cellSize) noexcept {
        auto interned = names.TryIntern(name);
        if (!interned) {
            return false;
        }

        HlodGridRecord record;
        record.grid.name = interned.Value();
        record.grid.cellSize = cellSize;
        record.grid.clientOnlyVisible = true;
        record.stage = stage;
        return grids.TryPushBack(record).IsOk();
    }

    // x에 있는 100cm 상자를 대신하는 Actor다.
    bool AddActor(const Guid& sourceCell, uint16 grid, double x) noexcept {
        HlodActorRecord record(allocator);
        record.entity = HlodActorEntityId(LayerAsset, sourceCell);
        record.sourceCell = sourceCell;
        record.stage = grids[grid].stage;
        record.grid = grid;
        record.boundsMin = Vec3d{x, 0.0, 0.0};
        record.boundsMax = Vec3d{x + 100.0, 100.0, 100.0};
        return actors.TryPushBack(Move(record)).IsOk();
    }

    bool UseNightLayer() noexcept {
        WorldLayerEntry entry(allocator);
        entry.priority = 7;
        return entry.layer.TryAssign(NightLayer, "").IsOk() &&
               settings.layers.TryPushBack(Move(entry)).IsOk();
    }

    Result<void> Plan(HlodCellPlanSet& out) noexcept {
        const Guid cells[] = {FirstCell, SecondCell};
        const WorldLayerType types[] = {WorldLayerType::Runtime};
        const Span<const WorldLayerType> typeView(types);
        const HlodCellPlanInput input{settings,
                                      names,
                                      typeView.Left(settings.layers.Size()),
                                      Span<const Guid>(cells),
                                      grids.View(),
                                      actors.View()};
        return PlanHlodCells(input, out);
    }

    Result<void> Plan() noexcept {
        return Plan(plan);
    }

    SystemAllocator allocator;
    NamePool names;
    WorldStreamingSettings settings;
    Array<HlodGridRecord> grids;
    Array<HlodActorRecord> actors;
    HlodCellPlanSet plan;
    bool ready = false;
};

} // namespace

TEST(HlodCellPlanner_StagesFollowEachOther) {
    PlannerFixture fixture;
    REQUIRE(fixture.ready && fixture.AddGrid("Main:Hlod0", 0, 1000) &&
            fixture.AddGrid("Main:Hlod1", 1, 100000));
    REQUIRE(fixture.AddActor(FirstCell, 0, 100.0) && fixture.AddActor(SecondCell, 0, 5100.0));
    REQUIRE(fixture.Plan());
    REQUIRE(fixture.plan.cells.Size() == 2);
    // 다음 단계는 앞 단계의 셀을 대신한다.
    const Guid first = fixture.plan.cells[0].id;
    const Guid second = fixture.plan.cells[1].id;
    REQUIRE(fixture.AddActor(first, 1, 100.0) && fixture.AddActor(second, 1, 5100.0));
    REQUIRE(fixture.Plan());
    REQUIRE(fixture.plan.cells.Size() == 3 && fixture.plan.dropped.IsEmpty());
    CHECK(fixture.plan.cells[0].id == first && fixture.plan.cells[1].id == second);

    const HlodCellPlan& near = fixture.plan.cells[0];
    CHECK(near.stage == 0 && near.cell.grid == 0 && near.cell.spatial);
    CHECK(near.cell.name.View() == "Main:Hlod0_L0_X0_Y0");
    REQUIRE(near.sources.Size() == 1);
    CHECK(near.sources[0].actor == fixture.actors[0].entity && near.sources[0].sourceCell == 0);

    const HlodCellPlan& far = fixture.plan.cells[2];
    CHECK(far.stage == 1 && far.cell.grid == 1);
    REQUIRE(far.sources.Size() == 2 && far.cell.rows.Size() == 2);
    for (usize index = 0; index < far.sources.Size(); ++index) {
        const HlodActorRecord& actor = fixture.actors[far.cell.rows[index]];
        CHECK(far.sources[index].actor == actor.entity);
        // 보통 셀 둘 뒤의 번호다.
        CHECK(far.sources[index].sourceCell == (actor.sourceCell == first ? 2u : 3u));
    }
}

TEST(HlodCellPlanner_DropsActorsWithoutTheirCell) {
    PlannerFixture fixture;
    REQUIRE(fixture.ready && fixture.AddGrid("Main:Hlod0", 0, 1000) &&
            fixture.AddGrid("Main:Hlod1", 1, 100000));
    REQUIRE(fixture.AddActor(FirstCell, 0, 100.0) && fixture.AddActor(MissingCell, 0, 5100.0));
    REQUIRE(fixture.Plan());
    REQUIRE(fixture.plan.cells.Size() == 1 && fixture.plan.dropped.Size() == 1);
    CHECK(fixture.plan.dropped[0] == 1);

    // 단계 1은 보통 셀을 대신할 수 없고, 빠진 셀을 대신하던 것도 빠진다.
    REQUIRE(fixture.AddActor(SecondCell, 1, 100.0) && fixture.AddActor(MissingCell, 1, 100.0) &&
            fixture.AddActor(fixture.plan.cells[0].id, 1, 100.0));
    REQUIRE(fixture.Plan());
    REQUIRE(fixture.plan.cells.Size() == 2 && fixture.plan.dropped.Size() == 3);
    CHECK(fixture.plan.dropped[0] == 1 && fixture.plan.dropped[1] == 2 &&
          fixture.plan.dropped[2] == 3);
    REQUIRE(fixture.plan.cells[1].cell.rows.Size() == 1);
    CHECK(fixture.plan.cells[1].cell.rows[0] == 4);
}

TEST(HlodCellPlanner_AlwaysLoadedGridMakesACell) {
    PlannerFixture fixture;
    REQUIRE(fixture.ready && fixture.AddGrid("Main:Far", 0, 1000));
    fixture.grids[0].spatiallyLoaded = false;
    REQUIRE(fixture.AddActor(FirstCell, 0, 100.0) && fixture.AddActor(SecondCell, 0, 90000.0));
    REQUIRE(fixture.Plan());
    REQUIRE(fixture.plan.cells.Size() == 1);
    const HlodCellPlan& cell = fixture.plan.cells[0];
    CHECK(!cell.cell.spatial && cell.cell.layers.IsEmpty() && cell.sources.Size() == 2);
    CHECK(cell.cell.name.View() == "Main:Far_NonSpatial");
    CHECK(cell.cell.contentBounds.min.x == 100.0 && cell.cell.contentBounds.max.x == 90100.0);
}

TEST(HlodCellPlanner_LayersSplitCells) {
    PlannerFixture fixture;
    REQUIRE(fixture.ready && fixture.UseNightLayer() && fixture.AddGrid("Main:Hlod0", 0, 1000));
    REQUIRE(fixture.AddActor(FirstCell, 0, 100.0) && fixture.AddActor(SecondCell, 0, 100.0));
    SoftObjectRef<Object> layer(fixture.allocator);
    REQUIRE(layer.TryAssign(NightLayer, ""));
    REQUIRE(fixture.actors[1].worldLayers.TryPushBack(Move(layer)));
    REQUIRE(fixture.Plan());
    REQUIRE(fixture.plan.cells.Size() == 2);
    CHECK(fixture.plan.cells[0].cell.layers.IsEmpty());
    CHECK(fixture.plan.cells[1].cell.layers.Size() == 1);
    CHECK(fixture.plan.cells[1].cell.priority == 7);
    CHECK(fixture.plan.cells[0].id != fixture.plan.cells[1].id);

    // 맵에서 없앤 층은 알리고 뺀다.
    fixture.settings.layers.Clear();
    REQUIRE(fixture.Plan());
    CHECK(fixture.plan.cells.Size() == 1);
    REQUIRE(fixture.plan.issues.Size() == 1);
    CHECK(fixture.plan.issues[0].kind == StreamingPartitionIssueKind::UnknownLayer &&
          fixture.plan.issues[0].row == 1);
}

TEST(HlodCellPlanner_RejectsBadInput) {
    PlannerFixture fixture;
    REQUIRE(fixture.ready && fixture.AddGrid("Main:Hlod0", 0, 1000) &&
            fixture.AddGrid("Main:Hlod1", 1, 2000));
    REQUIRE(fixture.AddActor(FirstCell, 0, 100.0) && fixture.AddActor(SecondCell, 0, 100.0));
    const auto fails = [&fixture](ErrorCode code) noexcept {
        const auto planned = fixture.Plan();
        return !planned && planned.Error() == code && fixture.plan.cells.IsEmpty() &&
               fixture.plan.dropped.IsEmpty();
    };
    fixture.actors[1].grid = 2;
    CHECK(fails(ErrorCode::CorruptData));
    fixture.actors[1].grid = 1;
    CHECK(fails(ErrorCode::CorruptData));
    fixture.actors[1].grid = 0;
    // 놓을 수 없는 상자다.
    fixture.actors[1].boundsMin.x = 1.0e300;
    fixture.actors[1].boundsMax.x = 1.1e300;
    CHECK(fails(ErrorCode::InvalidArgument));
    REQUIRE(fixture.plan.issues.Size() == 1);
    CHECK(fixture.plan.issues[0].row == 1);
}

TEST(HlodCellPlanner_RejectsRepeatedCells) {
    PlannerFixture fixture;
    REQUIRE(fixture.ready);
    const Guid cells[] = {FirstCell, FirstCell};
    const HlodCellPlanInput input{fixture.settings,        fixture.names,        {},
                                  Span<const Guid>(cells), fixture.grids.View(), {}};
    const auto planned = PlanHlodCells(input, fixture.plan);
    CHECK(!planned && planned.Error() == ErrorCode::CorruptData);
}

TEST(HlodCellPlanner_AllocationFailures) {
    PlannerFixture fixture;
    REQUIRE(fixture.ready && fixture.UseNightLayer() && fixture.AddGrid("Main:Hlod0", 0, 1000));
    REQUIRE(fixture.AddActor(FirstCell, 0, 100.0) && fixture.AddActor(MissingCell, 0, 5100.0));
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxAllocationFailures && !succeeded; ++attempt) {
        test::NFailAllocator failing(fixture.allocator);
        HlodCellPlanSet out(failing);
        failing.FailOnAttempt(attempt);
        const auto planned = fixture.Plan(out);
        succeeded = planned.IsOk();
        CHECK(succeeded || (planned.Error() == ErrorCode::OutOfMemory && out.cells.IsEmpty() &&
                            out.dropped.IsEmpty()));
    }

    CHECK(succeeded);
}

// 나눈 보통 셀의 id는 격자 설정에서 나온 값으로 만든 id와 같다.
TEST(StreamingCellPlanId_MatchesTheIdentity) {
    PlannerFixture fixture;
    REQUIRE(fixture.ready && fixture.UseNightLayer());
    StreamingCellPlan cell(fixture.allocator);
    cell.placement = StreamingCellPlacement{1, 2, 3, 0};
    REQUIRE(cell.layers.TryPushBack(static_cast<uint16>(0)));
    auto id = StreamingCellPlanId(fixture.allocator, fixture.names, fixture.settings, cell,
                                  SourceCellHlodStage);
    const AssetId layers[] = {NightLayer};
    StreamingCellIdentity identity;
    identity.grid = DefaultStreamingGridName;
    identity.cellSize = fixture.settings.mainGrid.cellSize;
    identity.placement = cell.placement;
    identity.layers = Span<const AssetId>(layers);
    auto expected = StreamingCellId(fixture.allocator, identity);
    REQUIRE(id && expected);
    CHECK(id.Value() == expected.Value());
}

} // namespace hlod_cell_planner_tests_file
