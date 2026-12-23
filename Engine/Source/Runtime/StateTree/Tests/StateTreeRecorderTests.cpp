#include "StateTreeTraceTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <StateTreeDebug/StateTreeRecorder.h>
#include <TestSupport/NFailAllocator.h>

// 바로 기록하는 관찰자의 시험이다(Docs/Design/StateTree 14.7절, SR8c): trace와 같은 기록, 상한,
// 할당 실패, 중단점.
#if !ROCKS_BUILD_RELEASE
namespace rocks::test {

namespace state_tree_recorder_tests_file {

namespace {

using namespace state_tree_trace_test;
using state_tree_exec_test::StateNamed;
using Status = StateTreeRunStatus;

constexpr uint32 SmallLimit = 64;
constexpr uint32 ManyTicks = 100;
constexpr uint32 SmallRuns = 4;
// 글의 상한을 여러 번 넘길 때까지 도는 tick 수의 상한이다.
constexpr uint32 MaxTextTicks = 20000;
// 실패하는 할당의 자리를 옮기는 횟수의 상한이다.
constexpr uint64 MaxFailures = 2000;

bool SameText(const StateTreeTimeline& left, StateTreeRecordedText leftText,
              const StateTreeTimeline& right, StateTreeRecordedText rightText) noexcept {
    return left.TextOf(leftText) == right.TextOf(rightText);
}

// tick만 빼고 같은지다.
bool SameTimeline(const StateTreeTimeline& left, const StateTreeTimeline& right) noexcept {
    if (left.Instance() != right.Instance() || left.Host() != right.Host() ||
        left.Asset() != right.Asset() || left.Owner() != right.Owner() ||
        left.OwnerName() != right.OwnerName() || left.OwnerType() != right.OwnerType() ||
        left.Events().Size() != right.Events().Size() ||
        left.Frames().Size() != right.Frames().Size() ||
        left.PathChanges().Size() != right.PathChanges().Size()) {
        return false;
    }

    for (usize index = 0; index < left.Events().Size(); ++index) {
        const StateTreeRecordedEvent& a = left.Events()[index];
        const StateTreeRecordedEvent& b = right.Events()[index];
        const Span<const StateTreeRecordedState> pathA = left.PathOf(a);
        const Span<const StateTreeRecordedState> pathB = right.PathOf(b);
        if (a.kind != b.kind || a.type != b.type || a.phase != b.phase || a.status != b.status ||
            a.priority != b.priority || a.state != b.state || a.target != b.target ||
            a.node != b.node || a.transition != b.transition || a.score != b.score ||
            a.asset != b.asset || a.worldTime != b.worldTime || a.value != b.value ||
            pathA.Size() != pathB.Size() || !SameText(left, a.text, right, b.text) ||
            !SameText(left, a.origin, right, b.origin) ||
            !SameText(left, a.payloadType, right, b.payloadType)) {
            return false;
        }

        for (usize state = 0; state < pathA.Size(); ++state) {
            if (!(pathA[state] == pathB[state])) {
                return false;
            }
        }
    }

    return true;
}

bool SameAsset(const StateTreeRecordedAsset& left, const StateTreeRecordedAsset& right) noexcept {
    if (left.number != right.number || left.name.View() != right.name.View() || !left.defined ||
        !right.defined || left.stateCount != right.stateCount ||
        left.nodeCount != right.nodeCount || left.transitionCount != right.transitionCount ||
        left.states.Size() != right.states.Size() || left.nodes.Size() != right.nodes.Size() ||
        left.transitions.Size() != right.transitions.Size()) {
        return false;
    }

    for (usize index = 0; index < left.states.Size(); ++index) {
        const StateTreeRecordedAsset::State& a = left.states[index];
        const StateTreeRecordedAsset::State& b = right.states[index];
        if (a.name.View() != b.name.View() || a.id != b.id || a.parent != b.parent) {
            return false;
        }
    }

    for (usize index = 0; index < left.nodes.Size(); ++index) {
        const StateTreeRecordedAsset::Node& a = left.nodes[index];
        const StateTreeRecordedAsset::Node& b = right.nodes[index];
        if (a.name.View() != b.name.View() || a.instanceType.View() != b.instanceType.View() ||
            a.id != b.id || a.state != b.state || a.kind != b.kind) {
            return false;
        }
    }

    for (usize index = 0; index < left.transitions.Size(); ++index) {
        const StateTreeRecordedAsset::Transition& a = left.transitions[index];
        const StateTreeRecordedAsset::Transition& b = right.transitions[index];
        if (a.id != b.id || a.state != b.state || a.trigger != b.trigger ||
            a.priority != b.priority) {
            return false;
        }
    }

    return true;
}

// 프레임이 사건을 빈틈 없이 나누는지다.
bool FramesCover(const StateTreeTimeline& timeline) noexcept {
    uint32 next = 0;
    for (const StateTreeRecordedFrame& frame : timeline.Frames()) {
        if (frame.firstEvent != next || frame.eventCount == 0 ||
            timeline.Events()[next].worldTime != frame.worldTime) {
            return false;
        }

        next += frame.eventCount;
    }

    return next == timeline.Events().Size();
}

bool SamePath(Span<const StateTreeRecordedState> left,
              Span<const StateTreeRecordedState> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// kept가 all의 뒤쪽과 같은지다: 사건, 글, 경로, 어느 자리의 활성 경로든.
bool IsTailOf(const StateTreeTimeline& kept, const StateTreeTimeline& all) noexcept {
    const uint32 dropped = static_cast<uint32>(kept.DroppedEvents());
    if (all.DroppedEvents() != 0 || dropped + kept.Events().Size() != all.Events().Size() ||
        !FramesCover(kept) || !SamePath(kept.PathAfter(0), all.PathAfter(dropped))) {
        return false;
    }

    for (uint32 index = 0; index < kept.Events().Size(); ++index) {
        const StateTreeRecordedEvent& event = kept.Events()[index];
        const StateTreeRecordedEvent& source = all.Events()[dropped + index];
        if (event.kind != source.kind || event.type != source.type ||
            event.worldTime != source.worldTime || event.value != source.value ||
            !SameText(kept, event.text, all, source.text) ||
            !SamePath(kept.PathOf(event), all.PathOf(source)) ||
            !SamePath(kept.PathAfter(index + 1), all.PathAfter(dropped + index + 1))) {
            return false;
        }
    }

    return true;
}

// Root[RT]{A[AT], B[BT]}다. Tick마다 A와 B를 오간다.
struct SwingTree : TraceTree {
    SwingTree() noexcept {
        ready = ready && !Goto(b, StateTreeTransitionTrigger::OnTick, a).IsNull();
    }
};

} // namespace

// 같은 사건을 받으면 trace를 거친 기록과 같다. 나란히 도는 tree와 노드의 값까지 본다.
TEST(StateTreeRecorder_SameAsTrace) {
    ParallelTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.a, StateTreeTransitionTrigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.EnterCondition(tree.b, "C", true).IsNull());
    SystemAllocator allocator;
    TraceRun trace(allocator, true, true);
    REQUIRE(trace.ready);
    ObjectRegistry& registry = tree.scene.registry;
    const ObjectAccessContext& access = tree.scene.access;
    const tags::TagDictionary* const tags = &tree.names.dictionary;
    StateTreeTraceRecorder traced(allocator, &registry, access, tags);
    StateTreeRecorder live(allocator, &registry, access, tags);
    EventFork fork(traced, live);
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    REQUIRE(run.ready);
    const TraceOwner owner(registry, access, tree.host);
    run.context.SetObjectAccess(&owner);
    run.data.SetDebugObserver(&fork);
    run.data.SetDebugWorldTime(1.0);
    REQUIRE(run.Starts());
    run.data.SetDebugWorldTime(2.0);
    REQUIRE(run.context.SendEvent(TagOf(tree.other), {}, tree.scene.N("Horn")));
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());

    StateTreeRecording recording(allocator);
    REQUIRE(trace.Read(allocator, recording));
    const StateTreeRecording& direct = live.Recording();
    CHECK(recording.LostRecords() == 0 && direct.LostRecords() == 0);
    CHECK(direct.MissingDefinitions() == 0 && live.DroppedRuns() == 0);
    CHECK(direct.LastWorldTime() == 2.0 && recording.LastWorldTime() == 2.0);
    REQUIRE(direct.Assets().Size() == 2 && recording.Assets().Size() == 2);
    for (const StateTreeRecordedAsset& asset : direct.Assets()) {
        const StateTreeRecordedAsset* const other = recording.FindAsset(asset.number);
        CHECK(other != nullptr && SameAsset(asset, *other));
    }

    REQUIRE(direct.Instances().Size() == 2 && recording.Instances().Size() == 2);
    for (const StateTreeTimeline& timeline : direct.Instances()) {
        const StateTreeTimeline* const other = recording.FindInstance(timeline.Instance());
        CHECK(other != nullptr && SameTimeline(timeline, *other));
        CHECK(FramesCover(timeline) && !timeline.IsRunning() && timeline.DroppedEvents() == 0);
    }
}

// 사건 상한을 넘으면 앞을 버리고, 남은 사건의 글과 활성 경로는 그대로다.
TEST(StateTreeRecorder_EventLimit) {
    TraceTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);
    SystemAllocator allocator;
    StateTreeRecorderOptions options;
    options.eventsPerRun = 2 * SmallLimit;
    options.totalEvents = 2 * SmallLimit;
    StateTreeRecorder recorder(allocator, &tree.scene.registry, tree.scene.access, nullptr,
                               options);
    StateTreeRecorder whole(allocator, &tree.scene.registry, tree.scene.access);
    EventFork fork(recorder, whole);
    ExecRun run(templ, tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.data.SetDebugObserver(&fork);
    REQUIRE(run.context.Start() == Status::Running);
    const uint64 id = run.data.DebugId();
    for (uint32 tick = 1; tick <= ManyTicks; ++tick) {
        run.data.SetDebugWorldTime(tick);
        REQUIRE(run.context.Tick(Step) == Status::Running);
        CHECK(recorder.Recording().FindInstance(id)->Events().Size() <= 2 * SmallLimit);
    }

    const StateTreeTimeline& all = *whole.Recording().FindInstance(id);
    const StateTreeTimeline* kept = recorder.Recording().FindInstance(id);
    CHECK(all.DroppedEvents() == 0 && all.Events().Size() > 2 * SmallLimit);
    REQUIRE(kept->DroppedEvents() + kept->Events().Size() == all.Events().Size());
    CHECK(FramesCover(*kept) && kept->PathChanges().IsEmpty());
    // B로 간 전환은 버렸지만 활성 상태는 안다.
    CHECK(PathIs(recorder.Recording(), kept->PathAfter(0), "Root.B"));
    usize texts = 0;
    for (usize index = 0; index < kept->Events().Size(); ++index) {
        const StateTreeRecordedEvent& event = kept->Events()[index];
        const StateTreeRecordedEvent& source = all.Events()[kept->DroppedEvents() + index];
        CHECK(event.kind == source.kind && event.type == source.type &&
              event.worldTime == source.worldTime);
        CHECK(SameText(*kept, event.text, all, source.text));
        texts += event.text.IsEmpty() ? 0 : 1;
    }

    CHECK(texts != 0);

    // 실행이 늘면 몫이 준다. 앞의 실행도 줄인다.
    ExecRun other(templ, allocator);
    REQUIRE(other.ready);
    other.data.SetDebugObserver(&recorder);
    REQUIRE(other.context.Start() == Status::Running);
    REQUIRE(recorder.Recording().Instances().Size() == 2);
    kept = recorder.Recording().FindInstance(id);
    CHECK(kept->Events().Size() <= SmallLimit && FramesCover(*kept));
    CHECK(PathIs(recorder.Recording(), kept->PathAfter(0), "Root.B"));

    // 멈춘 경로는 상한 뒤에도 남는다.
    REQUIRE(run.context.Stop() == Status::Stopped && other.context.Stop() == Status::Stopped);
    kept = recorder.Recording().FindInstance(id);
    REQUIRE(kept->PathChanges().Size() == 1 && !kept->IsRunning());
    CHECK(kept->PathOf(kept->Events()[kept->PathChanges()[0]]).IsEmpty());
}

// 한 프레임이 상한보다 길어도 앞을 버린다. 활성 경로가 계속 바뀌어도 남은 사건의 경로는 그대로다.
TEST(StateTreeRecorder_LongFrame) {
    SwingTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);
    SystemAllocator allocator;
    StateTreeRecorderOptions options;
    options.eventsPerRun = SmallLimit;
    StateTreeRecorder recorder(allocator, &tree.scene.registry, tree.scene.access, nullptr,
                               options);
    StateTreeRecorder whole(allocator, &tree.scene.registry, tree.scene.access);
    EventFork fork(recorder, whole);
    ExecRun run(templ, tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.data.SetDebugObserver(&fork);
    REQUIRE(run.context.Start() == Status::Running);
    const uint64 id = run.data.DebugId();
    for (uint32 tick = 0; tick < ManyTicks; ++tick) {
        REQUIRE(run.context.Tick(Step) == Status::Running);
        const StateTreeTimeline& kept = *recorder.Recording().FindInstance(id);
        CHECK(kept.Events().Size() <= SmallLimit && kept.Frames().Size() == 1);
        CHECK(IsTailOf(kept, *whole.Recording().FindInstance(id)));
    }

    const StateTreeTimeline& kept = *recorder.Recording().FindInstance(id);
    CHECK(kept.DroppedEvents() != 0 && !kept.PathChanges().IsEmpty());
    REQUIRE(run.context.Stop() == Status::Stopped);
}

// 글의 상한을 넘으면 사건 수가 남아도 앞을 버린다. 값을 남기지 않으면 글이 없다.
TEST(StateTreeRecorder_TextLimit) {
    SwingTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);
    SystemAllocator allocator;
    constexpr usize Limit = StateTreeRecorderOptions::MinTextBytesPerRun;
    StateTreeRecorderOptions options;
    options.eventsPerRun = StateTreeRecorderOptions::DefaultTotalEvents;
    StateTreeRecorder whole(allocator, &tree.scene.registry, tree.scene.access, nullptr, options);
    // 더 작게 정해도 가장 작은 상한이다.
    options.textBytesPerRun = 1;
    StateTreeRecorder recorder(allocator, &tree.scene.registry, tree.scene.access, nullptr,
                               options);
    options.recordValues = false;
    StateTreeRecorder silent(allocator, &tree.scene.registry, tree.scene.access, nullptr, options);
    EventFork both(recorder, whole);
    EventFork fork(both, silent);
    ExecRun run(templ, tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.data.SetDebugObserver(&fork);
    REQUIRE(run.context.Start() == Status::Running);
    const uint64 id = run.data.DebugId();
    bool within = true;
    uint32 ticks = 0;
    while (ticks < MaxTextTicks && whole.Recording().FindInstance(id)->TextBytes() <= 3 * Limit) {
        ++ticks;
        run.data.SetDebugWorldTime(ticks);
        REQUIRE(run.context.Tick(Step) == Status::Running);
        within = within && recorder.Recording().FindInstance(id)->TextBytes() <= Limit;
    }

    const StateTreeTimeline& all = *whole.Recording().FindInstance(id);
    const StateTreeTimeline& kept = *recorder.Recording().FindInstance(id);
    REQUIRE(all.TextBytes() > 3 * Limit);
    CHECK(within && kept.DroppedEvents() != 0 && kept.TextBytes() > Limit / 2);
    CHECK(IsTailOf(kept, all));
    const StateTreeTimeline& plain = *silent.Recording().FindInstance(id);
    CHECK(plain.TextBytes() == 0 && plain.DroppedEvents() == 0);
    REQUIRE(plain.Events().Size() == all.Events().Size());
    for (const StateTreeRecordedEvent& event : plain.Events()) {
        CHECK(event.value == StateTreeTraceValueResult::None);
    }

    REQUIRE(run.context.Stop() == Status::Stopped);
}

// 어느 할당이 실패해도 그 사건만 잃고 기록은 어긋나지 않는다.
TEST(StateTreeRecorder_AllocationFailure) {
    SwingTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);
    SystemAllocator allocator;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= MaxFailures; ++attempt) {
        NFailAllocator failing(allocator);
        StateTreeRecorder recorder(failing, &tree.scene.registry, tree.scene.access);
        StateTreeRecorder whole(allocator, &tree.scene.registry, tree.scene.access);
        EventFork fork(recorder, whole);
        ExecRun run(templ, tree.scene.env.allocator);
        REQUIRE(run.ready);
        run.data.SetDebugObserver(&fork);
        failing.FailOnAttempt(attempt);
        REQUIRE(run.context.Start() == Status::Running);
        const uint64 id = run.data.DebugId();
        for (uint32 tick = 1; tick <= SmallRuns; ++tick) {
            run.data.SetDebugWorldTime(tick);
            REQUIRE(run.context.Tick(Step) == Status::Running);
        }

        REQUIRE(run.context.Stop() == Status::Stopped);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        const StateTreeTimeline& all = *whole.Recording().FindInstance(id);
        const StateTreeTimeline* const kept = recorder.Recording().FindInstance(id);
        REQUIRE(kept != nullptr);
        const uint64 lost = recorder.Recording().LostRecords();
        CHECK(lost <= 1 && kept->Events().Size() + lost == all.Events().Size());
        CHECK(FramesCover(*kept) && !kept->IsRunning());
        for (const uint32 change : kept->PathChanges()) {
            CHECK(kept->Events()[change].kind == StateTreeDebugEventKind::ActiveStates);
        }

        if (!failed) {
            CHECK(lost == 0);
            break;
        }

        ++failures;
    }

    CHECK(failures != 0 && failures < MaxFailures);
}

// 실행 수의 상한을 넘으면 끝난 것부터 버린다. 도는 실행은 남는다.
TEST(StateTreeRecorder_RunLimit) {
    TraceTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);
    SystemAllocator allocator;
    StateTreeRecorderOptions options;
    options.runs = SmallRuns;
    StateTreeRecorder recorder(allocator, nullptr, {}, nullptr, options);
    ExecRun first(templ, allocator);
    ExecRun again(templ, allocator);
    REQUIRE(first.ready && again.ready);
    first.data.SetDebugObserver(&recorder);
    again.data.SetDebugObserver(&recorder);
    REQUIRE(first.context.Start() == Status::Running);
    const uint64 running = first.data.DebugId();
    uint64 ids[SmallRuns] = {};
    for (uint64& id : ids) {
        REQUIRE(again.context.Start() == Status::Running);
        id = again.data.DebugId();
        REQUIRE(again.context.Stop() == Status::Stopped);
    }

    // 다섯째 실행이 가장 오래 전에 끝난 것을 밀어냈다.
    const StateTreeRecording& recording = recorder.Recording();
    CHECK(recorder.DroppedRuns() == 1 && recording.Instances().Size() == SmallRuns);
    CHECK(recording.FindInstance(ids[0]) == nullptr);
    CHECK(recording.FindInstance(running) == &recording.Instances()[0]);
    for (usize index = 1; index < SmallRuns; ++index) {
        const StateTreeTimeline* const timeline = recording.FindInstance(ids[index]);
        REQUIRE(timeline != nullptr && timeline->Instance() == ids[index]);
        CHECK(!timeline->IsRunning());
    }

    // 남은 실행은 이어서 기록된다.
    const usize before = recording.FindInstance(running)->Events().Size();
    REQUIRE(first.context.Tick(Step) == Status::Running);
    CHECK(recording.FindInstance(running)->Events().Size() > before);

    // 모두 돌고 있으면 버리지 않는다.
    recorder.Clear();
    CHECK(recording.Instances().IsEmpty() && recorder.DroppedRuns() == 0);
    UniquePtr<ExecRun> runs[SmallRuns + 1];
    for (UniquePtr<ExecRun>& run : runs) {
        auto made = UniquePtr<ExecRun>::TryMake(allocator, templ, allocator);
        REQUIRE(made && made.Value()->ready);
        run = Move(made.Value());
        run->data.SetDebugObserver(&recorder);
        REQUIRE(run->context.Start() == Status::Running);
    }

    CHECK(recording.Instances().Size() == SmallRuns + 1 && recorder.DroppedRuns() == 0);
    // 비운 뒤의 첫 사건부터 지금 경로를 안다.
    REQUIRE(first.context.Tick(Step) == Status::Running);
    const StateTreeTimeline* const resumed = recording.FindInstance(running);
    REQUIRE(resumed != nullptr);
    CHECK(PathIs(recording, resumed->PathAfter(0), "Root.B"));
    for (UniquePtr<ExecRun>& run : runs) {
        CHECK(run->context.Stop() == Status::Stopped);
    }

    CHECK(first.context.Stop() == Status::Stopped);
}

// 중단점 셋을 id로 찾고, 풀 때까지 첫 번째만 알린다. 실행 하나만 볼 수도 있다.
TEST(StateTreeRecorder_Breakpoints) {
    TraceTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);
    Guid task;
    for (uint32 index = 0; index < templ->NodeCount(); ++index) {
        if (templ->Node(index).NodeName() == "AT") {
            task = templ->Node(index).NodeId();
        }
    }

    REQUIRE(task != Guid{} && templ->Transitions().Size() == 1);
    using BreakpointType = StateTreeBreakpointType;
    const StateTreeBreakpoint onTransition{templ->TransitionId(StateTreeIndex16{0}),
                                           BreakpointType::OnTransition};
    const StateTreeBreakpoint onExit{task, BreakpointType::OnExit};
    const StateTreeBreakpoint onEnter{templ->StateId(StateNamed(*templ, "B")),
                                      BreakpointType::OnEnter};
    SystemAllocator allocator;
    StateTreeRecorder recorder(allocator);
    struct Hits {
        uint32 count = 0;
        StateTreeBreakpointHit last;
    } hits;
    recorder.onBreakpoint = Delegate<void(const StateTreeBreakpointHit&)>::CreateLambda(
        [&hits](const StateTreeBreakpointHit& hit) noexcept {
            ++hits.count;
            hits.last = hit;
        });
    for (const StateTreeBreakpoint& breakpoint : {onEnter, onExit, onTransition, onExit}) {
        REQUIRE(recorder.AddBreakpoint(breakpoint));
    }

    CHECK(recorder.Breakpoints().Size() == 3);
    ExecRun run(templ, allocator);
    REQUIRE(run.ready);
    run.data.SetDebugObserver(&recorder);
    // 한 tick에 셋이 전환, 나가기, 들어가기 순으로 맞는다. 앞의 것을 지우면 다음 것이 첫 번째다.
    uint32 expected = 0;
    for (const StateTreeBreakpoint& breakpoint : {onTransition, onExit, onEnter}) {
        run.data.SetDebugWorldTime(0.0);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(recorder.Hit() == nullptr);
        run.data.SetDebugWorldTime(4.0);
        REQUIRE(run.context.Tick(Step) == Status::Running);
        ++expected;
        REQUIRE(recorder.Hit() != nullptr);
        CHECK(hits.count == expected && hits.last.breakpoint == breakpoint);
        CHECK(recorder.Hit()->breakpoint == breakpoint && recorder.Hit()->worldTime == 4.0 &&
              recorder.Hit()->instance == run.data.DebugId());
        REQUIRE(run.context.Stop() == Status::Stopped);
        CHECK(hits.count == expected);
        recorder.ClearHit();
        CHECK(recorder.RemoveBreakpoint(breakpoint) && !recorder.RemoveBreakpoint(breakpoint));
    }

    // 고른 실행이 아니면 보지 않는다.
    REQUIRE(recorder.AddBreakpoint(onEnter));
    REQUIRE(run.context.Start() == Status::Running);
    recorder.SetBreakpointInstance(run.data.DebugId() + 1);
    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(recorder.Hit() == nullptr);
    REQUIRE(run.context.Stop() == Status::Stopped && run.context.Start() == Status::Running);
    recorder.SetBreakpointInstance(run.data.DebugId());
    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(recorder.Hit() != nullptr);
    recorder.ClearBreakpoints();
    CHECK(recorder.Breakpoints().IsEmpty());
    REQUIRE(run.context.Stop() == Status::Stopped);
}

} // namespace state_tree_recorder_tests_file

} // namespace rocks::test
#endif
