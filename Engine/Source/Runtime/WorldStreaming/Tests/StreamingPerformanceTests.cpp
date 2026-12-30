#include "StreamingCellTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <WorldStreaming/StreamingPerformance.h>

// 늦은 셀의 등급과 그 바탕인 거리 비율의 시험이다(Docs/Design/WorldStreaming 4.7.4절, 5.5절 WS6).
namespace rocks::streaming_performance_tests_file {

using namespace streaming_cell_test;

namespace {

constexpr double SlowRatio = 0.25;
constexpr double BlockRatio = 0.125;
constexpr double RatioTolerance = 1.0e-9;
constexpr StreamingPerformanceLimits Limits{SlowRatio, BlockRatio};

bool IsNear(double value, double expected) noexcept {
    return math::Abs(value - expected) <= RatioTolerance;
}

StreamingPerformanceRating Rate(bool blockOnSlowStreaming, double ratio,
                                double blockingRatio) noexcept {
    SystemAllocator allocator;
    StreamingCellInfo cell(allocator);
    cell.blockOnSlowStreaming = blockOnSlowStreaming;
    StreamingCellDemand demand;
    demand.target = StreamingCellTarget::Activated;
    demand.ratio = ratio;
    demand.blockingRatio = blockingRatio;
    return RateStreamingCell(cell, demand, Limits);
}

} // namespace

TEST(StreamingPerformance_RatesByDistance) {
    struct Case {
        double ratio;
        StreamingPerformance expected;
    };
    const Case cases[] = {
        {0.0, StreamingPerformance::Immediate},
        {0.001, StreamingPerformance::Critical},
        {0.2499, StreamingPerformance::Critical},
        // 기준과 같으면 아직 넘지 않은 것이다.
        {0.25, StreamingPerformance::Slow},
        {0.4999, StreamingPerformance::Slow},
        {0.5, StreamingPerformance::Good},
        {1.0, StreamingPerformance::Good},
        {NoStreamingRatio, StreamingPerformance::Good},
    };
    for (const Case& item : cases) {
        const StreamingPerformanceRating rating = Rate(false, item.ratio, NoStreamingRatio);
        CHECK(rating.performance == item.expected);
        CHECK(!rating.blocks);
    }
}

TEST(StreamingPerformance_BlocksOnlyWhenGridAndSourceAsk) {
    // 소스가 셀 안에 있어도 격자가 기다리지 않으면 막지 않는다.
    CHECK(!Rate(false, 0.0, 0.0).blocks);
    CHECK(Rate(false, 0.0, 0.0).performance == StreamingPerformance::Immediate);
    // 격자는 기다려도 되지만 기다리는 소스가 없다.
    CHECK(!Rate(true, 0.0, NoStreamingRatio).blocks);
    CHECK(Rate(true, 0.0, NoStreamingRatio).performance == StreamingPerformance::Immediate);
    CHECK(Rate(true, 0.0, 0.0).blocks);
    CHECK(Rate(true, 0.0, 0.0).performance == StreamingPerformance::Immediate);
}

TEST(StreamingPerformance_BlockUsesItsOwnLimit) {
    // block_ratio는 0.125라 0.2는 slow_ratio로만 Critical이다. 막는 등급이 더 낮으면 막지 않는다.
    CHECK(Rate(true, 0.2, 0.2).performance == StreamingPerformance::Critical);
    CHECK(!Rate(true, 0.2, 0.2).blocks);
    CHECK(Rate(true, 0.1249, 0.1249).blocks);
    CHECK(Rate(true, 0.1249, 0.1249).performance == StreamingPerformance::Critical);
    CHECK(!Rate(true, 0.125, 0.125).blocks);
    // 막지 않는 소스가 셀 안에 있고, 막는 소스는 아직 다가오는 중이다(UE와 같다).
    CHECK(!Rate(true, 0.0, 0.1).blocks);
    CHECK(Rate(true, 0.0, 0.1).performance == StreamingPerformance::Immediate);
}

TEST(StreamingPerformance_ZeroLimitsLeaveOnlyImmediate) {
    SystemAllocator allocator;
    StreamingCellInfo cell(allocator);
    cell.blockOnSlowStreaming = true;
    StreamingCellDemand demand;
    demand.ratio = 0.01;
    demand.blockingRatio = 0.01;
    const StreamingPerformanceRating away = RateStreamingCell(cell, demand, {});
    CHECK(away.performance == StreamingPerformance::Good && !away.blocks);
    demand.ratio = 0.0;
    demand.blockingRatio = 0.0;
    const StreamingPerformanceRating inside = RateStreamingCell(cell, demand, {});
    CHECK(inside.performance == StreamingPerformance::Immediate && inside.blocks);
}

TEST(StreamingPerformance_MeasuresDistanceRatio) {
    CellTable table;
    REQUIRE(table.ready);
    // 셀 내용은 x 0–100이다. 가까운 면까지의 거리를 로드 범위 2000으로 나눈다.
    (void)table.AddAt(0.0);
    // 소스는 높이를 보지 않는 격자의 셀 바로 위에 있다.
    (void)table.AddNonSpatial();
    REQUIRE(table.Build());

    REQUIRE(table.Select(table.SourceAt(-500.0, 50.0, 50.0)));
    CHECK(IsNear(table.selection.Demands()[0].ratio, 0.25));
    CHECK(table.selection.Demands()[0].blockingRatio == NoStreamingRatio);
    CHECK(table.TargetOf(1) == StreamingCellTarget::Activated);
    CHECK(table.selection.Demands()[1].ratio == NoStreamingRatio);

    REQUIRE(table.Select(table.SourceAt(50.0, 50.0, 90000.0)));
    CHECK(table.selection.Demands()[0].ratio == 0.0);
}

TEST(StreamingPerformance_KeepsSmallestRatio) {
    CellTable table;
    REQUIRE(table.ready);
    (void)table.AddAt(0.0);
    REQUIRE(table.Build());
    Array<StreamingSource> sources(table.allocator);
    REQUIRE(sources.TryPushBack(table.SourceAt(-200.0)));
    REQUIRE(sources.TryPushBack(table.SourceAt(-1000.0)));
    sources[1].blockOnSlowLoading = true;
    REQUIRE(table.Select(sources.View()));
    CHECK(IsNear(table.selection.Demands()[0].ratio, 0.1));
    // 막는 소스만 본 비율이다.
    CHECK(IsNear(table.selection.Demands()[0].blockingRatio, 0.5));

    sources[0].blockOnSlowLoading = true;
    REQUIRE(table.Select(sources.View()));
    CHECK(IsNear(table.selection.Demands()[0].blockingRatio, 0.1));
}

TEST(StreamingPerformance_IgnoresDistanceWhenEveryCellIsWanted) {
    CellTable table;
    REQUIRE(table.ready);
    (void)table.AddAt(0.0);
    REQUIRE(table.Build());
    REQUIRE(table.selection.SelectAll(table.index, table.layerTargets.View()));
    CHECK(table.TargetOf(0) == StreamingCellTarget::Activated);
    CHECK(table.selection.Demands()[0].ratio == NoStreamingRatio);
    CHECK(table.selection.Demands()[0].blockingRatio == NoStreamingRatio);
}

} // namespace rocks::streaming_performance_tests_file
