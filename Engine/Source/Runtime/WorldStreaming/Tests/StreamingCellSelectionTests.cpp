#include "StreamingCellTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <TestSupport/NFailAllocator.h>

// 셀 선택과 정렬 시험이다(Docs/Design/WorldStreaming 4.4.2·4.5절·5.5절 WS5): 상태 합치기, 층 상태,
// 공간 밖 셀, 격자 고르기, 모양 여럿, 정렬 규칙 하나마다, 소스 순서 무관, 할당 실패.
using namespace rocks;
using namespace rocks::streaming_cell_test;

namespace streaming_cell_selection_tests_file {

namespace {

constexpr uint64 MaxAllocationFailures = 100;

} // namespace

// 격자 로드 범위 안 셀만 고르고, 소스가 없으면 공간 셀은 하나도 고르지 않는다.
TEST(StreamingCellSelection_PicksCellsInRange) {
    CellTable f;
    REQUIRE(f.ready);
    (void)f.AddAt(0.0);
    (void)f.AddAt(LoadingRange - 10.0);
    (void)f.AddAt(LoadingRange + 10.0);
    REQUIRE(f.Build());
    REQUIRE(f.Select(f.SourceAt(0.0)));
    CHECK(f.TargetOf(0) == StreamingCellTarget::Activated);
    CHECK(f.TargetOf(1) == StreamingCellTarget::Activated);
    CHECK(f.TargetOf(2) == StreamingCellTarget::Unloaded);
    CHECK(f.OrderIs({0, 1}));
    REQUIRE(f.Select(Span<const StreamingSource>()));
    CHECK(f.selection.Order().IsEmpty() && f.TargetOf(0) == StreamingCellTarget::Unloaded);
}

// 원하는 상태는 소스와 층 가운데 낮은 쪽이고, 여러 소스가 고르면 높은 쪽이다. 공간 밖 셀은 소스가
// 없어도 층만큼 바란다.
TEST(StreamingCellSelection_MergesTargets) {
    CellTable f;
    REQUIRE(f.ready);
    for (uint32 count = 0; count < 3; ++count) {
        (void)f.AddAt(100.0 * count);
    }

    for (uint32 count = 0; count < 3; ++count) {
        (void)f.AddNonSpatial();
    }

    REQUIRE(f.Build());
    for (const uint32 first : {0u, 3u}) {
        f.layerTargets[first] = StreamingCellTarget::Unloaded;
        f.layerTargets[first + 1] = StreamingCellTarget::Loaded;
    }

    StreamingSource loader = f.SourceAt(0.0);
    loader.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE(f.Select(loader));
    CHECK(f.TargetOf(0) == StreamingCellTarget::Unloaded);
    CHECK(f.TargetOf(1) == StreamingCellTarget::Loaded);
    CHECK(f.TargetOf(2) == StreamingCellTarget::Loaded);
    CHECK(f.TargetOf(3) == StreamingCellTarget::Unloaded);
    CHECK(f.TargetOf(4) == StreamingCellTarget::Loaded);
    CHECK(f.TargetOf(5) == StreamingCellTarget::Activated);

    // 활성 소스를 앞에 더하든 뒤에 더하든 같다.
    for (const bool activatorFirst : {false, true}) {
        Array<StreamingSource> sources(f.allocator);
        for (const bool activator : {activatorFirst, !activatorFirst}) {
            StreamingSource source = f.SourceAt(0.0);
            source.targetState = activator ? StreamingSourceTargetState::Activated
                                           : StreamingSourceTargetState::Loaded;
            REQUIRE(sources.TryPushBack(Move(source)));
        }

        REQUIRE(f.Select(sources.View()));
        CHECK(f.TargetOf(0) == StreamingCellTarget::Unloaded);
        CHECK(f.TargetOf(1) == StreamingCellTarget::Loaded);
        CHECK(f.TargetOf(2) == StreamingCellTarget::Activated);
    }
}

// 소스는 고른 격자의 셀만 본다.
TEST(StreamingCellSelection_FiltersGrids) {
    CellTable f;
    REQUIRE(f.ready);
    (void)f.AddAt(0.0);
    (void)f.AddAt(0.0, 0.0, 0.0, 0, DetailGrid);
    REQUIRE(f.Build());
    StreamingSource source = f.SourceAt(0.0);
    REQUIRE(f.Select(source));
    CHECK(f.selection.Order().Size() == 2);
    REQUIRE(source.targetGrids.TryPushBack(f.main));
    REQUIRE(f.Select(source));
    CHECK(f.OrderIs({0}));
    source.targetBehavior = StreamingSourceTargetBehavior::Exclude;
    REQUIRE(f.Select(source));
    CHECK(f.OrderIs({1}));
}

// 모양이 여럿이면 하나라도 닿는 셀을 고르고, 정렬 값은 가장 작은 것이다. 못 쓰는 모양만 있으면
// 아무것도 고르지 않는다.
TEST(StreamingCellSelection_CombinesShapes) {
    CellTable f;
    REQUIRE(f.ready);
    (void)f.AddAt(0.0);
    (void)f.AddAt(9000.0);
    (void)f.AddAt(5000.0);
    REQUIRE(f.Build());
    StreamingSource source = f.SourceAt(0.0);
    StreamingSourceShape around;
    StreamingSourceShape distant;
    distant.useGridLoadingRange = false;
    distant.radius = 200.0f;
    distant.location = Vec3d(9000.0, 0.0, 0.0);
    REQUIRE(source.shapes.TryPushBack(around) && source.shapes.TryPushBack(distant));
    REQUIRE(f.Select(source));
    CHECK(f.OrderIs({0, 1}));
    CHECK(f.selection.Demands()[1].spatialOrder == 0.0);
    source.shapes.Clear();
    around.loadingRangeScale = 0.0f;
    REQUIRE(source.shapes.TryPushBack(around));
    REQUIRE(f.Select(source));
    CHECK(f.selection.Order().IsEmpty());
}

// 규칙 1: 활성을 바라는 셀이 먼저이고, 그 안에서는 소스 priority의 최솟값이 작은 셀이 먼저다.
TEST(StreamingCellSelection_OrdersByTargetThenSource) {
    CellTable f;
    REQUIRE(f.ready);
    (void)f.AddAt(0.0);
    (void)f.AddAt(10000.0);
    (void)f.AddAt(20000.0);
    REQUIRE(f.Build());
    f.layerTargets[0] = StreamingCellTarget::Loaded;
    Array<StreamingSource> sources(f.allocator);
    const uint8 priorities[] = {StreamingSourcePriority::Highest, StreamingSourcePriority::Low,
                                StreamingSourcePriority::High};
    for (uint32 at = 0; at < 3; ++at) {
        StreamingSource source = f.SourceAt(10000.0 * at);
        source.priority = priorities[at];
        REQUIRE(sources.TryPushBack(Move(source)));
    }

    REQUIRE(f.Select(sources.View()));
    CHECK(f.OrderIs({2, 1, 0}));
    // 더 급한 소스가 함께 고르면 그 값을 쓴다.
    StreamingSource urgent = f.SourceAt(10000.0);
    urgent.priority = StreamingSourcePriority::Highest;
    REQUIRE(sources.TryPushBack(Move(urgent)));
    REQUIRE(f.Select(sources.View()));
    CHECK(f.OrderIs({1, 2, 0}));
}

// 규칙 2·3: 높은 단계가 먼저이고, 다음은 셀 priority다. 둘 다 거리보다 앞선다.
TEST(StreamingCellSelection_OrdersByLevelThenPriority) {
    CellTable f;
    REQUIRE(f.ready);
    (void)f.AddAt(0.0);
    f.AddAt(500.0).priority = -1;
    (void)f.AddAt(1500.0, 0.0, 0.0, 2);
    f.AddAt(1000.0).priority = 3;
    REQUIRE(f.Build());
    REQUIRE(f.Select(f.SourceAt(50.0, 50.0)));
    CHECK(f.OrderIs({2, 1, 0, 3}));
}

// 공간 밖 셀은 보통 소스의 공간 셀보다 먼저이고, 급한 소스의 셀보다 나중이다.
TEST(StreamingCellSelection_OrdersNonSpatialCells) {
    CellTable f;
    REQUIRE(f.ready);
    (void)f.AddAt(0.0, 0.0, 0.0, 3);
    (void)f.AddNonSpatial();
    REQUIRE(f.Build());
    StreamingSource source = f.SourceAt(0.0);
    REQUIRE(f.Select(source));
    CHECK(f.OrderIs({1, 0}));
    source.priority = StreamingSourcePriority::High;
    REQUIRE(f.Select(source));
    CHECK(f.OrderIs({0, 1}));
}

// 규칙 4: 소스가 든 셀, 가까운 셀, 앞쪽 셀이 먼저다. 속도가 있으면 움직이는 쪽이 앞이다. 다 같으면
// 셀 번호 순이다.
TEST(StreamingCellSelection_OrdersBySpace) {
    CellTable f;
    REQUIRE(f.ready);
    // 뒤, 앞, 소스가 든 셀, 앞쪽 먼 셀이다. 소스는 (50, 50)에 있고 +X를 본다.
    (void)f.AddAt(-1000.0);
    (void)f.AddAt(1000.0);
    (void)f.AddAt(0.0);
    (void)f.AddAt(1500.0);
    REQUIRE(f.Build());
    StreamingSource source = f.SourceAt(50.0, 50.0);
    REQUIRE(f.Select(source));
    CHECK(f.selection.Demands()[2].spatialOrder == 0.0);
    // 앞쪽은 방향 값이 0이라 거리와 무관하게 같고, 번호로 정한다. 뒤쪽은 1에 거리 비를 곱한다.
    CHECK(f.selection.Order()[3] == 0);
    const double behind = f.selection.Demands()[0].spatialOrder;
    CHECK(behind > 0.225 && behind < 0.226);

    source.velocity = Vec3d(-600.0, 0.0, 0.0);
    REQUIRE(f.Select(source));
    CHECK(f.selection.Demands()[0].spatialOrder < f.selection.Demands()[1].spatialOrder);
    CHECK(f.selection.Demands()[1].spatialOrder < f.selection.Demands()[3].spatialOrder);
    CHECK(f.OrderIs({0, 2, 1, 3}) || f.OrderIs({2, 0, 1, 3}));

    // 옆을 보면 두 쪽 모두 거리로만 정해진다.
    source.velocity = Vec3d{};
    source.rotation = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    REQUIRE(f.Select(source));
    CHECK(f.OrderIs({2, 1, 0, 3}) || f.OrderIs({2, 0, 1, 3}));
}

// 서버 방식은 소스 없이 모든 셀을 층 상태만큼 고른다. 순서는 높은 단계 → 셀 priority → 번호다.
TEST(StreamingCellSelection_SelectsEveryCell) {
    CellTable f;
    REQUIRE(f.ready);
    (void)f.AddAt(0.0);
    f.AddAt(50000.0).priority = -1;
    (void)f.AddAt(90000.0, 0.0, 0.0, 2);
    (void)f.AddAt(100.0);
    (void)f.AddNonSpatial();
    (void)f.AddAt(200.0);
    REQUIRE(f.Build());
    f.layerTargets[3] = StreamingCellTarget::Unloaded;
    f.layerTargets[0] = StreamingCellTarget::Loaded;
    REQUIRE(f.selection.SelectAll(f.index, f.layerTargets.View()));
    CHECK(f.OrderIs({4, 2, 1, 5, 0}));
    CHECK(f.TargetOf(0) == StreamingCellTarget::Loaded);
    CHECK(f.TargetOf(2) == StreamingCellTarget::Activated);
    CHECK(f.TargetOf(3) == StreamingCellTarget::Unloaded);
    CHECK(f.selection.Demands()[1].sourcePriority == StreamingSourcePriority::Normal);

    CHECK(f.selection.SelectAll(f.index, f.layerTargets.View().Left(2)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(f.selection.Order().IsEmpty() && f.selection.Demands().IsEmpty());

    bool finished = false;
    for (uint64 attempt = 1; attempt < MaxAllocationFailures && !finished; ++attempt) {
        test::NFailAllocator failing(f.allocator);
        StreamingCellSelection selection(failing);
        failing.FailOnAttempt(attempt);
        const auto selected = selection.SelectAll(f.index, f.layerTargets.View());
        finished = selected.IsOk();
        CHECK(finished || (selected.Error() == ErrorCode::OutOfMemory &&
                           selection.Order().IsEmpty() && selection.Demands().IsEmpty()));
    }

    CHECK(finished);
}

// 층 표의 크기가 다르면 거절하고, 할당이 실패하면 OutOfMemory다. 둘 다 결과가 빈다.
TEST(StreamingCellSelection_Failures) {
    CellTable f;
    REQUIRE(f.ready);
    for (uint32 count = 0; count < 4; ++count) {
        (void)f.AddAt(100.0 * count);
    }

    REQUIRE(f.Build());
    const StreamingSource source = f.SourceAt(0.0);
    const Span<const StreamingSource> sources(&source, 1);
    REQUIRE(f.Select(source));
    CHECK(f.selection.Select(f.index, sources, f.layerTargets.View().Left(3)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(f.selection.Order().IsEmpty() && f.selection.Demands().IsEmpty());

    bool finished = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAllocationFailures && !finished; ++attempt) {
        test::NFailAllocator failing(f.allocator);
        StreamingCellSelection selection(failing);
        failing.FailOnAttempt(attempt);
        const auto selected = selection.Select(f.index, sources, f.layerTargets.View());
        finished = selected.IsOk();
        if (!finished) {
            ++failures;
            CHECK(selected.Error() == ErrorCode::OutOfMemory);
            CHECK(selection.Order().IsEmpty() && selection.Demands().IsEmpty());
        }
    }

    CHECK(finished && failures > 0);
}

} // namespace streaming_cell_selection_tests_file
