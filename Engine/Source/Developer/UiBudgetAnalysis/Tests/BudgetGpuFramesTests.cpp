#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <UiBudgetAnalysis/BudgetGpuFrames.h>

// GPU 집계(Docs/Design/UiToolkit 50.2절 "GPU 측정"): 프레임 번호 범위 맞춤, 깊이 0 구간 합(바쁜
// 시간), 한 프레임의 그래프 여럿, 다른 queue 무시, 빠진 프레임 Error, pass별 합과 이름 목록.
// 주입한 TraceModelGpuScope·TraceModelGpuFrame 배열로 본다(시간 무관).
using namespace rocks;
using namespace rocks::ui::budget;

namespace budget_gpu_frames_tests_file {

namespace {

constexpr uint16 GraphicsQueue = 0;
constexpr uint16 ComputeQueue = 1;
constexpr uint32 SceneId = 10;
constexpr uint32 PresentId = 11;
constexpr uint32 InnerId = 12;
// 1 tick = 1 ms가 되는 빈도다.
constexpr uint64 MillisecondTicks = 1000;

TraceModelGpuScope Scope(uint16 queue, uint32 nameId, uint64 frame, uint64 begin, uint64 end,
                         uint32 depth = 0) {
    TraceModelGpuScope scope;
    scope.queue = queue;
    scope.nameId = nameId;
    scope.depth = depth;
    scope.frame = frame;
    scope.beginTick = begin;
    scope.endTick = end;
    return scope;
}

TraceModelGpuFrame Frame(uint16 queue, uint64 frame, uint64 begin, uint64 end) {
    TraceModelGpuFrame record;
    record.queue = queue;
    record.frame = frame;
    record.beginTick = begin;
    record.endTick = end;
    return record;
}

bool Near(double value, double expected) {
    const double difference = value - expected;
    return difference < 1e-9 && difference > -1e-9;
}

} // namespace

TEST(UiBudgetAnalysis_GpuFramesSumDepthZeroScopesPerFrame) {
    SystemAllocator allocator;
    const TraceModelGpuScope scopes[] = {
        // 프레임 1은 범위 밖이다.
        Scope(GraphicsQueue, SceneId, 1, 0, 5),
        // 프레임 2: 그래프 둘(대상 둘) — 깊이 0 구간 셋의 합 2 + 3 + 1 = 6, 깊이 1은 빼고.
        Scope(GraphicsQueue, SceneId, 2, 10, 12),
        Scope(GraphicsQueue, InnerId, 2, 10, 11, 1),
        Scope(GraphicsQueue, PresentId, 2, 13, 16),
        Scope(GraphicsQueue, SceneId, 2, 20, 21),
        // 다른 queue는 보지 않는다.
        Scope(ComputeQueue, SceneId, 2, 10, 30),
        // 프레임 3: 하나.
        Scope(GraphicsQueue, SceneId, 3, 40, 44),
    };
    const TraceModelGpuFrame records[] = {
        Frame(GraphicsQueue, 1, 0, 6),   Frame(GraphicsQueue, 2, 9, 17),
        Frame(GraphicsQueue, 2, 19, 22), Frame(ComputeQueue, 2, 0, 100),
        Frame(GraphicsQueue, 3, 39, 45),
    };

    Array<BudgetGpuFrame> frames(allocator);
    CHECK(ReadBudgetGpuFrames(Span<const TraceModelGpuScope>(scopes),
                              Span<const TraceModelGpuFrame>(records), GraphicsQueue, {2, 3},
                              MillisecondTicks, frames));
    CHECK(frames.Size() == 2);
    if (frames.Size() != 2) {
        return;
    }

    CHECK(Near(frames[0].busy, 6.0));
    CHECK(frames[0].passes == 3);
    CHECK(frames[0].records == 2);
    // 간격은 같은 번호 기록의 처음 시작(9)에서 마지막 끝(22)까지다.
    CHECK(Near(frames[0].span, 13.0));
    CHECK(Near(frames[1].busy, 4.0));
    CHECK(frames[1].passes == 1);
    CHECK(Near(frames[1].span, 6.0));
}

TEST(UiBudgetAnalysis_GpuFramesRejectMissingFramesAndBadInput) {
    SystemAllocator allocator;
    const TraceModelGpuScope scopes[] = {Scope(GraphicsQueue, SceneId, 2, 10, 12)};
    const TraceModelGpuFrame records[] = {Frame(GraphicsQueue, 2, 9, 13)};
    const Span<const TraceModelGpuScope> scopeView(scopes);
    const Span<const TraceModelGpuFrame> recordView(records);
    Array<BudgetGpuFrame> frames(allocator);

    // 프레임 3의 기록이 없다 — 값을 추정하지 않는다.
    auto missing =
        ReadBudgetGpuFrames(scopeView, recordView, GraphicsQueue, {2, 3}, MillisecondTicks, frames);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(frames.IsEmpty());

    // 다른 queue에는 기록이 없다.
    auto otherQueue =
        ReadBudgetGpuFrames(scopeView, recordView, ComputeQueue, {2, 2}, MillisecondTicks, frames);
    CHECK(!otherQueue && otherQueue.Error() == ErrorCode::NotFound);

    auto zeroFirst =
        ReadBudgetGpuFrames(scopeView, recordView, GraphicsQueue, {0, 2}, MillisecondTicks, frames);
    CHECK(!zeroFirst && zeroFirst.Error() == ErrorCode::InvalidArgument);
    auto reversed =
        ReadBudgetGpuFrames(scopeView, recordView, GraphicsQueue, {3, 2}, MillisecondTicks, frames);
    CHECK(!reversed && reversed.Error() == ErrorCode::InvalidArgument);
    auto zeroFrequency =
        ReadBudgetGpuFrames(scopeView, recordView, GraphicsQueue, {2, 2}, 0, frames);
    CHECK(!zeroFrequency && zeroFrequency.Error() == ErrorCode::CorruptData);

    // 끝이 시작보다 앞인 구간.
    const TraceModelGpuScope backwards[] = {Scope(GraphicsQueue, SceneId, 2, 12, 10)};
    auto broken = ReadBudgetGpuFrames(Span<const TraceModelGpuScope>(backwards), recordView,
                                      GraphicsQueue, {2, 2}, MillisecondTicks, frames);
    CHECK(!broken && broken.Error() == ErrorCode::CorruptData);

    // 기록이 있고 구간이 없는 프레임은 바쁜 시간 0이다(그린 pass가 없다).
    const TraceModelGpuFrame onlyRecord[] = {Frame(GraphicsQueue, 5, 1, 2)};
    CHECK(ReadBudgetGpuFrames(scopeView, Span<const TraceModelGpuFrame>(onlyRecord), GraphicsQueue,
                              {5, 5}, MillisecondTicks, frames));
    CHECK(frames.Size() == 1);
    if (frames.Size() == 1) {
        CHECK(Near(frames[0].busy, 0.0));
        CHECK(frames[0].passes == 0);
    }
}

TEST(UiBudgetAnalysis_GpuPassFramesAndNames) {
    SystemAllocator allocator;
    const TraceModelGpuScope scopes[] = {
        Scope(GraphicsQueue, SceneId, 2, 10, 12),
        Scope(GraphicsQueue, InnerId, 2, 10, 11, 1),
        Scope(GraphicsQueue, PresentId, 2, 13, 16),
        Scope(GraphicsQueue, SceneId, 2, 20, 21),
        Scope(ComputeQueue, InnerId, 3, 0, 9),
        Scope(GraphicsQueue, PresentId, 4, 30, 31),
        // 범위 밖이다.
        Scope(GraphicsQueue, InnerId, 9, 0, 1),
    };
    const Span<const TraceModelGpuScope> view(scopes);

    Array<double> times(allocator);
    CHECK(ReadBudgetGpuPassFrames(view, GraphicsQueue, SceneId, {2, 4}, MillisecondTicks, times));
    CHECK(times.Size() == 3);
    if (times.Size() == 3) {
        // 프레임 2는 그래프 둘의 같은 pass 합, 프레임 3·4에는 없다.
        CHECK(Near(times[0], 3.0));
        CHECK(Near(times[1], 0.0));
        CHECK(Near(times[2], 0.0));
    }

    // 깊이와 상관없이 이름으로 더한다.
    CHECK(ReadBudgetGpuPassFrames(view, GraphicsQueue, InnerId, {2, 4}, MillisecondTicks, times));
    CHECK(times.Size() == 3 && Near(times[0], 1.0));

    Array<uint32> names(allocator);
    CHECK(ListBudgetGpuPassNames(view, GraphicsQueue, {2, 4}, names));
    // 깊이 0만, 처음 나온 순서로, 한 번씩.
    CHECK(names.Size() == 2);
    if (names.Size() == 2) {
        CHECK(names[0] == SceneId);
        CHECK(names[1] == PresentId);
    }

    auto invalid = ListBudgetGpuPassNames(view, GraphicsQueue, {0, 1}, names);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    auto passInvalid =
        ReadBudgetGpuPassFrames(view, GraphicsQueue, SceneId, {4, 2}, MillisecondTicks, times);
    CHECK(!passInvalid && passInvalid.Error() == ErrorCode::InvalidArgument);
}

} // namespace budget_gpu_frames_tests_file
