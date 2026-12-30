#include "StateTreeTraceTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <StateTreeDebug/StateTreeDebugger.h>
#include <StateTreeDebug/StateTreeRecorder.h>

// 기록을 시각으로 훑는 디버거 모델의 시험이다(Docs/Design/StateTree 14.7절, SR8c).
#if !ROCKS_BUILD_RELEASE
namespace rocks::test {

namespace state_tree_debugger_tests_file {

namespace {

using namespace state_tree_trace_test;
using Status = StateTreeRunStatus;

constexpr uint32 LiveLimit = 64;
constexpr uint32 LiveTicks = 100;

// 1초에 시작(Root.A), 2초에 전환(Root.B), 3·4초에 tick, 5초에 멈춘 기록이다.
struct DebuggerScene {
    explicit DebuggerScene(const StateTreeRecorderOptions& options = {}) noexcept
        : recorder(allocator, nullptr, {}, nullptr, options), run(tree.Build(), allocator),
          view(recorder.Recording()) {
        run.data.SetDebugObserver(&recorder);
        ready = tree.ready && run.ready;
    }

    bool Start() noexcept {
        run.data.SetDebugWorldTime(1.0);
        const bool started = ready && run.context.Start() == Status::Running;
        id = run.data.DebugId();
        return started;
    }

    bool TickAt(double seconds) noexcept {
        run.data.SetDebugWorldTime(seconds);
        return run.context.Tick(Step) == Status::Running;
    }

    bool Record() noexcept {
        if (!Start() || !TickAt(2.0) || !TickAt(3.0) || !TickAt(4.0)) {
            return false;
        }

        run.data.SetDebugWorldTime(5.0);
        return run.context.Stop() == Status::Stopped;
    }

    // 보는 시각과 그때의 활성 경로다.
    bool Shows(double seconds, StringView path) noexcept {
        return view.ScrubTime() == seconds && PathIs(recorder.Recording(), view.ActivePath(), path);
    }

    TraceTree tree;
    SystemAllocator allocator;
    StateTreeRecorder recorder;
    ExecRun run;
    StateTreeDebugger view;
    uint64 id = 0;
    bool ready = false;
};

} // namespace

// 보이는 프레임은 보는 시각보다 늦지 않은 마지막 프레임이다.
TEST(StateTreeDebugger_Scrub) {
    DebuggerScene scene;
    REQUIRE(scene.Record());
    StateTreeDebugger& view = scene.view;
    // 고르지 않았거나 없는 실행이면 아무것도 보이지 않는다.
    for (const uint64 instance : {uint64{0}, scene.id + 1}) {
        view.SelectInstance(instance);
        view.SetScrubTime(3.0);
        CHECK(view.Selected() == nullptr && view.Frame() == nullptr);
        CHECK(view.FrameEvents().IsEmpty() && view.ActivePath().IsEmpty());
        CHECK(!view.HasPreviousFrame() && !view.HasNextFrame() && !view.HasPreviousChange() &&
              !view.HasNextChange());
        CHECK(!view.StepToNextFrame() && view.ScrubTime() == 3.0);
    }

    view.SelectInstance(scene.id);
    REQUIRE(view.Selected() != nullptr && view.Selected()->Frames().Size() == 5);
    view.SetScrubTime(0.5);
    CHECK(view.Frame() == nullptr && view.ActivePath().IsEmpty() && view.FrameEvents().IsEmpty());
    struct ScrubCase {
        double seconds;
        double frame;
        StringView path;
    };

    for (const ScrubCase& item : {ScrubCase{1.0, 1.0, "Root.A"}, ScrubCase{1.9, 1.0, "Root.A"},
                                  ScrubCase{2.0, 2.0, "Root.B"}, ScrubCase{4.5, 4.0, "Root.B"},
                                  ScrubCase{5.0, 5.0, ""}, ScrubCase{100.0, 5.0, ""}}) {
        view.SetScrubTime(item.seconds);
        REQUIRE(view.Frame() != nullptr);
        CHECK(view.Frame()->worldTime == item.frame && scene.Shows(item.seconds, item.path));
        CHECK(!view.FrameEvents().IsEmpty());
        for (const StateTreeRecordedEvent& event : view.FrameEvents()) {
            CHECK(event.worldTime == item.frame);
        }
    }

    CHECK(!view.IsRunningAt(scene.id, 0.5) && view.IsRunningAt(scene.id, 1.0));
    CHECK(view.IsRunningAt(scene.id, 5.0) && !view.IsRunningAt(scene.id, 5.5));
    CHECK(!view.IsRunningAt(scene.id + 1, 3.0));
}

// 앞뒤 프레임과 활성 상태가 바뀐 프레임으로 간다. 갈 데가 없으면 그대로다.
TEST(StateTreeDebugger_Steps) {
    DebuggerScene scene;
    REQUIRE(scene.Record());
    StateTreeDebugger& view = scene.view;
    view.SelectInstance(scene.id);
    view.SetScrubTime(0.0);
    CHECK(!view.HasPreviousFrame() && !view.StepToPreviousFrame() && view.HasNextFrame());
    CHECK(!view.HasPreviousChange() && !view.StepToPreviousChange() && view.HasNextChange());
    for (const double seconds : {1.0, 2.0, 3.0, 4.0, 5.0}) {
        CHECK(view.HasNextFrame() && view.StepToNextFrame() && view.ScrubTime() == seconds);
    }

    CHECK(!view.HasNextFrame() && !view.StepToNextFrame() && view.ScrubTime() == 5.0);
    for (const double seconds : {4.0, 3.0, 2.0, 1.0}) {
        CHECK(view.HasPreviousFrame() && view.StepToPreviousFrame());
        CHECK(view.ScrubTime() == seconds);
    }

    CHECK(!view.StepToPreviousFrame() && view.ScrubTime() == 1.0);

    view.SetScrubTime(0.0);
    CHECK(view.StepToNextChange() && scene.Shows(1.0, "Root.A"));
    CHECK(view.StepToNextChange() && scene.Shows(2.0, "Root.B"));
    CHECK(view.StepToNextChange() && scene.Shows(5.0, ""));
    CHECK(!view.HasNextChange() && !view.StepToNextChange() && view.ScrubTime() == 5.0);
    CHECK(view.StepToPreviousChange() && scene.Shows(2.0, "Root.B"));
    // 프레임 사이에서는 보이는 프레임이 기준이다.
    view.SetScrubTime(3.5);
    CHECK(view.HasPreviousChange() && view.StepToPreviousChange() && view.ScrubTime() == 2.0);
    CHECK(view.StepToPreviousChange() && scene.Shows(1.0, "Root.A"));
    CHECK(!view.StepToPreviousChange() && view.ScrubTime() == 1.0);
}

// 기록이 늘고 앞이 버려져도 보는 시각이 가리키는 것은 같다.
TEST(StateTreeDebugger_Live) {
    StateTreeRecorderOptions options;
    options.eventsPerRun = LiveLimit;
    DebuggerScene scene(options);
    REQUIRE(scene.Start());
    StateTreeDebugger& view = scene.view;
    view.SelectInstance(scene.id);
    view.SetScrubTime(2.0);
    CHECK(PathIs(scene.recorder.Recording(), view.ActivePath(), "Root.A"));
    for (uint32 tick = 2; tick <= LiveTicks; ++tick) {
        REQUIRE(scene.TickAt(tick));
        const StateTreeRecordedFrame* const frame = view.Frame();
        // 2초의 프레임이 버려진 뒤에는 보이는 것이 없다.
        CHECK(frame == nullptr || (frame->worldTime == 2.0 && scene.Shows(2.0, "Root.B")));
    }

    CHECK(view.Frame() == nullptr && view.Selected()->DroppedEvents() != 0);
    CHECK(view.IsRunningAt(scene.id, LiveTicks + 1.0));
    view.SetScrubTime(scene.recorder.Recording().LastWorldTime());
    CHECK(scene.Shows(LiveTicks, "Root.B") && !view.HasNextFrame());
    // 남은 첫 프레임까지 간다.
    while (view.StepToPreviousFrame()) {
        CHECK(PathIs(scene.recorder.Recording(), view.ActivePath(), "Root.B"));
    }

    CHECK(view.Frame() == view.Selected()->Frames().Data() && !view.HasPreviousChange());
    REQUIRE(scene.run.context.Stop() == Status::Stopped);
}

} // namespace state_tree_debugger_tests_file

} // namespace rocks::test
#endif
