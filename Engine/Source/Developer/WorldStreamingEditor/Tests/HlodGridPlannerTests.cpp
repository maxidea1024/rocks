#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Streaming/HlodGridSettings.h>
#include <WorldStreamingEditor/HlodGridPlanner.h>
#include <WorldStreamingEditor/HlodSourceCells.h>

// HLOD 격자 정하기와 소스 셀의 해시 시험이다(Docs/Design/Hlod 2.2·2.4절): 자동 격자의 이름과 크기,
// 앞 단계가 큰 사용자 격자일 때, 층으로 고르는 사용자 격자, 비운 소스 격자 이름, 한 격자에 두 단계,
// 넘침, 행 해시가 보는 것과 보지 않는 것.
using namespace rocks;
namespace hlod_grid_planner_tests_file {

namespace {

constexpr AssetId NearLayer{Guid{0x4c41, 1}};
constexpr AssetId FarLayer{Guid{0x4c41, 2}};
constexpr uint64 MaxAllocationFailures = 400;

struct GridFixture {
    GridFixture() noexcept : names(allocator), settings(allocator), plan(allocator) {
        ready = names.Initialize().IsOk();
        settings.mainGrid.cellSize = 1000;
        settings.mainGrid.loadingRange = 3000;
        settings.mainGrid.origin = Vec3d(5.0, 6.0, 7.0);
        settings.mainGrid.priority = 9;
        settings.mainGrid.blockOnSlowStreaming = true;
    }

    ~GridFixture() {
        CHECK(names.Shutdown().IsOk());
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    // 층 layer를 담는 사용자 격자를 더한다. source가 비면 주 격자다.
    HlodGridSettings* AddGrid(StringView name, StringView source, AssetId layer, int32 cellSize,
                              int32 range) noexcept {
        HlodGridSettings grid(allocator);
        grid.name = Intern(name);
        grid.sourceGrid = source.IsEmpty() ? Name{} : Intern(source);
        grid.cellSize = cellSize;
        grid.loadingRange = range;
        SoftObjectRef<Object> reference(allocator);
        if (!reference.TryAssign(layer, "") || !grid.layers.TryPushBack(Move(reference)) ||
            !settings.hlodGrids.TryPushBack(Move(grid))) {
            return nullptr;
        }

        return &settings.hlodGrids[settings.hlodGrids.Size() - 1];
    }

    bool Plan(Span<const HlodGridUse> uses) noexcept {
        return PlanHlodGrids(settings, names, uses, plan).IsOk();
    }

    bool IsGrid(usize index, StringView name, int32 cellSize, int32 range) noexcept {
        const HlodGridRecord& record = plan.grids[index];
        return record.grid.name == Intern(name) && record.grid.cellSize == cellSize &&
               record.grid.loadingRange == range;
    }

    SystemAllocator allocator;
    NamePool names;
    WorldStreamingSettings settings;
    HlodGridPlan plan;
    bool ready = false;
};

} // namespace

// 자동 격자는 단계마다 하나이고 앞 단계의 두 배다. 나머지 값은 소스 격자를 따른다.
TEST(HlodGridPlanner_AutomaticGrids) {
    GridFixture fixture;
    REQUIRE(fixture.ready);
    const HlodGridUse uses[] = {{0, 1, FarLayer}, {0, 0, NearLayer}, {0, 0, FarLayer}};
    REQUIRE(fixture.Plan(uses));
    REQUIRE(fixture.plan.grids.Size() == 2 && fixture.plan.problem == HlodGridProblem::None);
    CHECK(fixture.IsGrid(0, "Main:Hlod0", 2000, 6000));
    CHECK(fixture.IsGrid(1, "Main:Hlod1", 4000, 12000));
    const uint16 expected[] = {1, 0, 0};
    for (usize index = 0; index < 3; ++index) {
        CHECK(fixture.plan.gridOfUse[index] == expected[index]);
    }

    for (const HlodGridRecord& record : fixture.plan.grids) {
        CHECK(record.sourceGrid == fixture.Intern("Main") && record.sourceLoadingRange == 3000);
        CHECK(record.grid.origin.x == 5.0 && record.grid.origin.z == 7.0 && record.grid.is2D);
        CHECK(record.grid.clientOnlyVisible && !record.grid.blockOnSlowStreaming);
        CHECK(record.grid.priority == 0 && record.spatiallyLoaded);
    }

    REQUIRE(fixture.Plan({}));
    CHECK(fixture.plan.grids.IsEmpty() && fixture.plan.gridOfUse.IsEmpty());
}

// 사용자 격자는 소스 격자와 층이 모두 맞아야 쓴다. 다음 단계의 자동 격자는 앞 단계에서 가장 큰 공간
// 격자의 두 배다.
TEST(HlodGridPlanner_UserGrids) {
    GridFixture fixture;
    REQUIRE(fixture.ready);
    StreamingGrid other;
    other.name = fixture.Intern("Props");
    other.cellSize = 500;
    other.loadingRange = 800;
    REQUIRE(fixture.settings.additionalGrids.TryPushBack(other));
    REQUIRE(fixture.AddGrid("Wide", "main", NearLayer, 8000, 30000) != nullptr);
    // 이름이 다른 격자의 것이라 주 격자의 층에는 쓰지 않는다.
    REQUIRE(fixture.AddGrid("Wide", "Props", FarLayer, 700, 900) != nullptr);
    const HlodGridUse uses[] = {
        {0, 0, NearLayer}, {0, 0, FarLayer}, {0, 1, FarLayer}, {1, 0, FarLayer}, {1, 1, NearLayer}};
    REQUIRE(fixture.Plan(uses));
    REQUIRE(fixture.plan.grids.Size() == 5);
    CHECK(fixture.IsGrid(0, "Main:Hlod0", 2000, 6000));
    CHECK(fixture.IsGrid(1, "Main:Wide", 8000, 30000));
    CHECK(fixture.IsGrid(2, "Props:Wide", 700, 900));
    CHECK(fixture.IsGrid(3, "Main:Hlod1", 16000, 60000));
    CHECK(fixture.IsGrid(4, "Props:Hlod1", 1400, 1800));
    CHECK(fixture.plan.gridOfUse[0] == 1 && fixture.plan.gridOfUse[1] == 0 &&
          fixture.plan.gridOfUse[2] == 3 && fixture.plan.gridOfUse[3] == 2 &&
          fixture.plan.gridOfUse[4] == 4);

    // 늘 올라와 있는 격자의 크기는 다음 단계에 쓰지 않는다.
    fixture.settings.hlodGrids[0].spatiallyLoaded = false;
    fixture.settings.hlodGrids[0].sourceGrid = Name{};
    REQUIRE(fixture.Plan(uses));
    REQUIRE(fixture.plan.grids.Size() == 5);
    CHECK(!fixture.plan.grids[1].spatiallyLoaded);
    CHECK(fixture.IsGrid(3, "Main:Hlod1", 4000, 12000));
}

TEST(HlodGridPlanner_Problems) {
    GridFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddGrid("Wide", "", NearLayer, 8000, 30000) != nullptr);
    const HlodGridUse twoStages[] = {{0, 0, NearLayer}, {0, 1, FarLayer}, {0, 1, NearLayer}};
    REQUIRE(fixture.Plan(twoStages));
    CHECK(fixture.plan.problem == HlodGridProblem::TwoStages && fixture.plan.problemUse == 2);
    CHECK(fixture.plan.grids.IsEmpty() && fixture.plan.gridOfUse.IsEmpty());

    fixture.settings.hlodGrids.Clear();
    fixture.settings.mainGrid.loadingRange = NumericLimits<int32>::Max() / 2;
    const HlodGridUse first[] = {{0, 0, NearLayer}};
    REQUIRE(fixture.Plan(first));
    CHECK(fixture.plan.problem == HlodGridProblem::None && fixture.plan.grids.Size() == 1);
    const HlodGridUse second[] = {{0, 0, NearLayer}, {0, 1, NearLayer}};
    REQUIRE(fixture.Plan(second));
    CHECK(fixture.plan.problem == HlodGridProblem::TooLarge && fixture.plan.problemUse == 1);

    const HlodGridUse wrongGrid[] = {{1, 0, NearLayer}};
    const HlodGridUse wrongStage[] = {{0, 8, NearLayer}};
    for (const Span<const HlodGridUse> uses :
         {Span<const HlodGridUse>(wrongGrid), Span<const HlodGridUse>(wrongStage)}) {
        CHECK(PlanHlodGrids(fixture.settings, fixture.names, uses, fixture.plan).Error() ==
              ErrorCode::InvalidArgument);
    }
}

TEST(HlodGridPlanner_AllocationFailures) {
    GridFixture fixture;
    REQUIRE(fixture.ready && fixture.AddGrid("Wide", "", NearLayer, 8000, 30000) != nullptr);
    const HlodGridUse uses[] = {{0, 0, NearLayer}, {0, 0, FarLayer}, {0, 1, FarLayer}};
    bool succeeded = false;
    for (uint64 failure = 1; failure <= MaxAllocationFailures && !succeeded; ++failure) {
        test::NFailAllocator failing(fixture.allocator);
        HlodGridPlan plan(failing);
        failing.FailOnAttempt(failure);
        auto planned = PlanHlodGrids(fixture.settings, fixture.names, uses, plan);
        succeeded = planned.IsOk();
        CHECK(succeeded || (planned.Error() == ErrorCode::OutOfMemory && plan.grids.IsEmpty()));
    }

    CHECK(succeeded);
}

// 해시는 행의 entity와 상자만 본다.
TEST(HlodSourceCells_RowHash) {
    SystemAllocator allocator;
    Array<StreamingActorDescriptor> rows(allocator);
    for (uint64 index = 0; index < 3; ++index) {
        StreamingActorDescriptor row(allocator);
        row.entity = Guid{0x524f57, index + 1};
        row.boundsMin = Vec3d(static_cast<double>(index) * 10.0, 0.0, 0.0);
        row.boundsMax = Vec3d(static_cast<double>(index) * 10.0 + 5.0, 5.0, 5.0);
        REQUIRE(rows.TryPushBack(Move(row)));
    }

    StreamingCellPlan cell(allocator);
    CHECK(!IsHlodSourceCell(cell));
    REQUIRE(cell.rows.TryPushBack(0u) && cell.rows.TryPushBack(2u));
    CHECK(IsHlodSourceCell(cell));
    const auto hash = [&]() noexcept {
        auto made = HashHlodSourceRows(allocator, rows.View(), cell);
        CHECK(made);
        return made ? made.Value() : ContentHash{};
    };
    const ContentHash base = hash();
    cell.rows[0] = 2;
    cell.rows[1] = 0;
    CHECK(hash() == base);
    rows[0].spatiallyLoaded = false;
    rows[0].boundsMin.y = -0.0;
    rows[1].boundsMax.x += 1.0;
    CHECK(hash() == base);
    rows[2].boundsMax.z += 1.0;
    CHECK(!(hash() == base));
    rows[2].boundsMax.z -= 1.0;
    CHECK(hash() == base);
    rows[2].entity.low += 1;
    CHECK(!(hash() == base));
    cell.spatial = false;
    CHECK(!IsHlodSourceCell(cell));
}

} // namespace hlod_grid_planner_tests_file
