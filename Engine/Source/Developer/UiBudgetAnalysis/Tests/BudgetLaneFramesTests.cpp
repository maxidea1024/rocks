#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <UiBudgetAnalysis/BudgetLaneFrames.h>

// 렌더 lane CPU 집계(Docs/Design/UiToolkit 50.2절 "렌더 lane"): 측정 창 고르기, 짓기·잔여 합,
// 잔여 안 자손 한 번만, 손실·끝 없는 구간 Error. 주입한 TraceModel 구간 배열로 본다(시간 무관).
using namespace rocks;
using namespace rocks::ui::budget;

namespace budget_lane_frames_tests_file {

namespace {

// 이름 id다(모델 이름 표 대신 시험이 정한다).
constexpr uint32 MeasureId = 1;
constexpr uint32 RenderId = 2;
constexpr uint32 BuildId = 3;
constexpr uint32 SubmitId = 4;
constexpr uint32 AcquireId = 5;
constexpr uint32 ExecuteId = 6;
constexpr uint32 PassId = 7;
// 1 tick = 1 ms가 되는 빈도다.
constexpr uint64 MillisecondTicks = 1000;

BudgetLaneScopeIds TestIds() {
    BudgetLaneScopeIds ids;
    ids.measure = MeasureId;
    ids.render = RenderId;
    ids.build = BuildId;
    ids.submit = SubmitId;
    ids.acquire = AcquireId;
    return ids;
}

void AddScope(TraceModelThread& thread, uint32 nameId, uint64 begin, uint64 end, uint32 depth,
              bool ended = true) {
    TraceModelScope scope;
    scope.nameId = nameId;
    scope.beginTick = begin;
    scope.endTick = end;
    scope.depth = depth;
    scope.ended = ended;
    CHECK(thread.scopes.TryPushBack(scope));
}

// 렌더 프레임 하나: [begin, begin+10) 렌더, 그 안에 짓기 2, 실행 7(그 안에 pass 3·제출 2·획득 1 —
// 제출 아래 자손 하나는 다시 세지 않는다).
void AddFrame(TraceModelThread& thread, uint64 begin) {
    AddScope(thread, RenderId, begin, begin + 10, 1);
    AddScope(thread, BuildId, begin, begin + 2, 2);
    AddScope(thread, ExecuteId, begin + 2, begin + 9, 2);
    AddScope(thread, AcquireId, begin + 2, begin + 3, 3);
    AddScope(thread, PassId, begin + 3, begin + 6, 3);
    AddScope(thread, SubmitId, begin + 6, begin + 8, 3);
    AddScope(thread, PassId, begin + 6, begin + 7, 4);
}

bool Near(double value, double expected) {
    const double difference = value - expected;
    return difference < 1e-9 && difference > -1e-9;
}

} // namespace

TEST(UiBudgetAnalysis_LaneFramesSplitUiBuildAndResidual) {
    SystemAllocator allocator;
    TraceModelThread lane(allocator);
    AddFrame(lane, 0);
    AddFrame(lane, 20);
    AddFrame(lane, 40);
    TraceModelThread game(allocator);
    AddScope(game, MeasureId, 15, 55, 0);

    TraceModelThread threads[] = {Move(game), Move(lane)};
    Array<BudgetLaneFrame> frames(allocator);
    CHECK(ReadBudgetLaneFrames(Span<const TraceModelThread>(threads), TestIds(), 0,
                               MillisecondTicks, frames));
    // 창 [15, 55] 안에서 시작하고 끝난 프레임은 20·40에서 시작한 둘이다.
    CHECK(frames.Size() == 2);
    for (const BudgetLaneFrame& frame : frames) {
        // 렌더 10 − (획득 1 + 제출 2) = 7, 짓기 2, 잔여 3.
        CHECK(Near(frame.ui, 7.0));
        CHECK(Near(frame.build, 2.0));
        CHECK(Near(frame.residual, 3.0));
    }
}

TEST(UiBudgetAnalysis_LaneFramesPickTheCaseWindowInOrder) {
    SystemAllocator allocator;
    TraceModelThread lane(allocator);
    AddFrame(lane, 0);
    AddFrame(lane, 100);
    AddFrame(lane, 120);
    TraceModelThread game(allocator);
    AddScope(game, MeasureId, 0, 50, 0);
    AddScope(game, MeasureId, 90, 150, 0);
    // 끝나지 않은 측정 구간은 경우로 세지 않는다.
    AddScope(game, MeasureId, 200, 0, 0, false);

    TraceModelThread threads[] = {Move(game), Move(lane)};
    const Span<const TraceModelThread> view(threads);
    Array<BudgetLaneFrame> frames(allocator);
    CHECK(ReadBudgetLaneFrames(view, TestIds(), 0, MillisecondTicks, frames));
    CHECK(frames.Size() == 1);
    CHECK(ReadBudgetLaneFrames(view, TestIds(), 1, MillisecondTicks, frames));
    CHECK(frames.Size() == 2);
    auto missing = ReadBudgetLaneFrames(view, TestIds(), 2, MillisecondTicks, frames);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(frames.IsEmpty());
}

TEST(UiBudgetAnalysis_LaneFramesIgnoreScopesAfterTheWindow) {
    SystemAllocator allocator;
    TraceModelThread lane(allocator);
    AddFrame(lane, 0);
    // 창 안에서 시작해 창 뒤에 끝난 구간은 세지 않는다.
    AddFrame(lane, 25);
    // 창 뒤에 시작해 끝나지 않은 구간(다음 경우의 데움 등)은 보지 않는다.
    AddScope(lane, RenderId, 60, 0, 1, false);
    TraceModelThread game(allocator);
    AddScope(game, MeasureId, 0, 30, 0);

    TraceModelThread threads[] = {Move(game), Move(lane)};
    Array<BudgetLaneFrame> frames(allocator);
    CHECK(ReadBudgetLaneFrames(Span<const TraceModelThread>(threads), TestIds(), 0,
                               MillisecondTicks, frames));
    CHECK(frames.Size() == 1);
}

TEST(UiBudgetAnalysis_LaneFramesRejectBrokenTraces) {
    SystemAllocator allocator;
    Array<BudgetLaneFrame> frames(allocator);

    // 창 안 렌더 구간에 끝이 없다.
    {
        TraceModelThread lane(allocator);
        AddScope(lane, RenderId, 5, 0, 1, false);
        TraceModelThread game(allocator);
        AddScope(game, MeasureId, 0, 30, 0);
        TraceModelThread threads[] = {Move(game), Move(lane)};
        auto read = ReadBudgetLaneFrames(Span<const TraceModelThread>(threads), TestIds(), 0,
                                         MillisecondTicks, frames);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
    }

    // 렌더 구간 안 제출 구간에 끝이 없다.
    {
        TraceModelThread lane(allocator);
        AddScope(lane, RenderId, 5, 15, 1);
        AddScope(lane, SubmitId, 6, 0, 2, false);
        TraceModelThread game(allocator);
        AddScope(game, MeasureId, 0, 30, 0);
        TraceModelThread threads[] = {Move(game), Move(lane)};
        auto read = ReadBudgetLaneFrames(Span<const TraceModelThread>(threads), TestIds(), 0,
                                         MillisecondTicks, frames);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
    }

    // 어느 스레드든 손실·짝 없는 끝이 있다.
    {
        TraceModelThread lane(allocator);
        AddFrame(lane, 0);
        lane.lostRecords = 1;
        TraceModelThread game(allocator);
        AddScope(game, MeasureId, 0, 30, 0);
        TraceModelThread threads[] = {Move(game), Move(lane)};
        auto read = ReadBudgetLaneFrames(Span<const TraceModelThread>(threads), TestIds(), 0,
                                         MillisecondTicks, frames);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
    }

    {
        TraceModelThread game(allocator);
        AddScope(game, MeasureId, 0, 30, 0);
        game.orphanEnds = 1;
        TraceModelThread threads[] = {Move(game)};
        auto read = ReadBudgetLaneFrames(Span<const TraceModelThread>(threads), TestIds(), 0,
                                         MillisecondTicks, frames);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
    }

    // tick 빈도 0.
    {
        TraceModelThread game(allocator);
        AddScope(game, MeasureId, 0, 30, 0);
        TraceModelThread threads[] = {Move(game)};
        auto read =
            ReadBudgetLaneFrames(Span<const TraceModelThread>(threads), TestIds(), 0, 0, frames);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
    }
}

TEST(UiBudgetAnalysis_LaneFramesWithoutOptionalScopes) {
    SystemAllocator allocator;
    TraceModelThread lane(allocator);
    AddFrame(lane, 0);
    TraceModelThread game(allocator);
    AddScope(game, MeasureId, 0, 30, 0);
    TraceModelThread threads[] = {Move(game), Move(lane)};
    const Span<const TraceModelThread> view(threads);

    // 제출·획득·짓기 이름이 없는 trace는 잔여·짓기 0이다.
    BudgetLaneScopeIds ids;
    ids.measure = MeasureId;
    ids.render = RenderId;
    Array<BudgetLaneFrame> frames(allocator);
    CHECK(ReadBudgetLaneFrames(view, ids, 0, MillisecondTicks, frames));
    CHECK(frames.Size() == 1);
    if (frames.Size() == 1) {
        CHECK(Near(frames[0].ui, 10.0));
        CHECK(Near(frames[0].build, 0.0));
        CHECK(Near(frames[0].residual, 0.0));
    }

    // 렌더 이름이 없으면 프레임이 없다(실행기의 프레임 수 대조가 잡는다).
    ids.render = BudgetMissingScopeName;
    CHECK(ReadBudgetLaneFrames(view, ids, 0, MillisecondTicks, frames));
    CHECK(frames.IsEmpty());

    // 측정 이름이 없으면 NotFound다.
    ids.measure = BudgetMissingScopeName;
    auto missing = ReadBudgetLaneFrames(view, ids, 0, MillisecondTicks, frames);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

} // namespace budget_lane_frames_tests_file
