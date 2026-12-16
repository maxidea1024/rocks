#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiWindowHost/Window/FrameSamples.h>
#include <UiWindowHost/Window/FrameStats.h>

// 예산 측정 표본 시험이다(Docs/Design/UiToolkit 50.2절 UB1): 백분위는 정렬한 표본의 nearest-rank,
// 표본은 미리 잡은 수까지만 받고, UI CPU 합은 slot 대기를 빼며, 제출 시간에서 slot 대기를 가른다.
// 시간을 재지 않고 주입한 값으로 본다.

namespace frame_samples_tests_file {

using namespace rocks;

namespace {

constexpr uint32 LongRun = 600;
constexpr uint32 ShortRun = 20;

} // namespace

// 1부터 n까지의 p50·p95는 ceil(0.5n)·ceil(0.95n)번째 값이고 최대는 n이다. 순서와 상관없다.
TEST(UiWindowHost_FramePercentilesUseNearestRank) {
    SystemAllocator allocator;
    Array<double> values(allocator);
    for (uint32 value = LongRun; value > 0; --value) {
        REQUIRE(values.TryPushBack(static_cast<double>(value)));
    }

    const ui::FramePercentiles many = ui::ComputeFramePercentiles(values.View());
    CHECK(many.p50 == 300 && many.p95 == 570 && many.maximum == LongRun);
    values.Clear();
    for (uint32 value = 1; value <= ShortRun; ++value) {
        REQUIRE(values.TryPushBack(static_cast<double>(value)));
    }

    const ui::FramePercentiles few = ui::ComputeFramePercentiles(values.View());
    CHECK(few.p50 == 10 && few.p95 == 19 && few.maximum == ShortRun);
    double single[] = {7};
    const ui::FramePercentiles one = ui::ComputeFramePercentiles(Span<double>(single, 1));
    CHECK(one.p50 == 7 && one.p95 == 7 && one.maximum == 7);
    const ui::FramePercentiles none = ui::ComputeFramePercentiles({});
    CHECK(none.p50 == 0 && none.p95 == 0 && none.maximum == 0);
}

// 표본은 Reserve한 수까지만 받는다(측정 중 늘리지 않는다). UI CPU 합은 SlotWait을 뺀 단계 합이다.
TEST(UiWindowHost_FrameSamplesHoldReservedRowsAndExcludeSlotWait) {
    SystemAllocator allocator;
    ui::FrameSamples samples(allocator);
    CHECK(samples.Reserve(0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(samples.Reserve(3));
    for (uint32 frame = 1; frame <= 3; ++frame) {
        ui::FrameSampleRow row;
        row.stages[static_cast<usize>(ui::FrameStage::Layout)] = frame;
        row.stages[static_cast<usize>(ui::FrameStage::Submit)] = 0.5;
        row.stages[static_cast<usize>(ui::FrameStage::SlotWait)] = 10.0 * frame;
        row.drawnWindows = 1;
        REQUIRE(samples.Add(row));
    }

    CHECK(samples.IsFull() && samples.Count() == 3);
    CHECK(samples.Add({}).Error() == ErrorCode::CapacityExceeded);
    const ui::FramePercentiles cpu = samples.UiCpu();
    CHECK(cpu.p50 == 2.5 && cpu.maximum == 3.5);
    const ui::FramePercentiles wait = samples.Stage(ui::FrameStage::SlotWait);
    CHECK(wait.p50 == 20 && wait.maximum == 30);
    CHECK(samples.Row(0).drawnWindows == 1);
    // Clear는 행만 버리고 칸은 둔다(데움 행을 측정 직전에 비울 때) — 다시 3행까지 받는다.
    samples.Clear();
    CHECK(samples.Count() == 0 && !samples.IsFull());
    for (uint32 frame = 1; frame <= 3; ++frame) {
        REQUIRE(samples.Add({}));
    }

    CHECK(samples.IsFull() && samples.Add({}).Error() == ErrorCode::CapacityExceeded);
    // 다시 잡으면 앞 표본을 버린다.
    REQUIRE(samples.Reserve(1));
    CHECK(samples.Count() == 0 && !samples.IsFull());
}

// 제출 시간 가운데 slot 대기를 SlotWait으로 옮긴다. 있는 시간보다 많이 옮기라고 해도 있는 만큼만
// 옮기고, 측정 중이 아니면 무시한다. 로그를 꺼도 마지막 프레임 값과 끝낸 프레임 수는 남는다.
TEST(UiWindowHost_FrameStatsReassignSplitsSubmitWait) {
    ui::FrameStats stats;
    stats.SetEnabled(true);
    stats.SetLogging(false);
    stats.Reassign(ui::FrameStage::Submit, ui::FrameStage::SlotWait, 1.0);
    stats.Begin();
    stats.Mark(ui::FrameStage::Submit);
    stats.Reassign(ui::FrameStage::Submit, ui::FrameStage::SlotWait, 1.0e9);
    stats.EndFrame(0);
    CHECK(stats.CompletedFrames() == 1);
    CHECK(stats.LastFrame(ui::FrameStage::Submit) == 0);
    CHECK(stats.LastFrame(ui::FrameStage::SlotWait) >= 0);
    stats.Begin();
    stats.EndFrame(0);
    CHECK(stats.CompletedFrames() == 2 && stats.LastFrame(ui::FrameStage::SlotWait) == 0);
    stats.SetEnabled(false);
    stats.Begin();
    stats.EndFrame(0);
    CHECK(stats.CompletedFrames() == 2);
}

} // namespace frame_samples_tests_file
