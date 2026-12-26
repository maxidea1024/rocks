#include "StateTreeTraceTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <StateTreeDebug/StateTreeEventText.h>

// 실행 사건을 trace에 쓰고 다시 읽는 시험이다(Docs/Design/StateTree 14.5·14.6절, SR8b): 사건의 모든
// 칸, 정의, 프레임, 잘리거나 바뀐 파일.
#if !ROCKS_BUILD_RELEASE
namespace rocks::test {

namespace state_tree_trace_tests_file {

namespace {

using namespace state_tree_trace_test;
using Status = StateTreeRunStatus;

constexpr double FirstTime = 1.0;
constexpr double SecondTime = 2.5;
// 잘라 보는 간격이다(소수라 기록의 경계와 어긋난다).
constexpr usize CutStride = 13;
constexpr usize FlipStride = 11;
constexpr uint8 FlippedBits = 0xa5;

// 받은 사건을 적어 두고 기록기에 넘긴다.
class Tee final : public StateTreeDebugObserver {
public:
    struct Seen {
        StateTreeRecordedEvent event;
        uint64 instance = 0;
        uint64 host = 0;
    };

    Tee(Allocator& allocator, StateTreeTraceRecorder& recorder) noexcept
        : events(allocator), path(allocator), recorder_(recorder) {
    }

    void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept override {
        Seen seen;
        seen.instance = event.instance;
        seen.host = event.host;
        seen.event.kind = event.kind;
        seen.event.type = event.type;
        seen.event.phase = event.phase;
        seen.event.status = event.status;
        seen.event.priority = event.priority;
        seen.event.state = event.state;
        seen.event.target = event.target;
        seen.event.node = event.node;
        seen.event.transition = event.transition;
        seen.event.score = event.score;
        seen.event.asset = event.templ->Number();
        seen.event.worldTime = event.worldTime;
        if (event.kind == StateTreeDebugEventKind::ActiveStates) {
            const StateTreeActiveStates& active = event.data->ExecutionState().activeStates;
            seen.event.pathBegin = static_cast<uint32>(path.Size());
            seen.event.pathCount = active.Num();
            for (uint32 index = 0; index < active.Num(); ++index) {
                StateTreeRecordedState state;
                state.asset = event.data->TemplateOf(active.TreeOf(index))->Number();
                state.state = active[index].state;
                REQUIRE(path.TryPushBack(state));
            }
        }

        REQUIRE(events.TryPushBack(seen));
        recorder_.OnStateTreeEvent(event);
    }

    Array<Seen> events;
    Array<StateTreeRecordedState> path;

private:
    StateTreeTraceRecorder& recorder_;
};

bool SameEvent(const StateTreeRecordedEvent& left, const StateTreeRecordedEvent& right) noexcept {
    return left.kind == right.kind && left.type == right.type && left.phase == right.phase &&
           left.status == right.status && left.priority == right.priority &&
           left.state == right.state && left.target == right.target && left.node == right.node &&
           left.transition == right.transition && left.score == right.score &&
           left.asset == right.asset && left.worldTime == right.worldTime &&
           left.pathCount == right.pathCount;
}

// recording의 정의가 templ의 것과 모두 같은지다.
bool DefinesAll(const StateTreeRecording& recording, const StateTreeTemplate& templ) noexcept {
    const StateTreeRecordedAsset* const asset = recording.FindAsset(templ.Number());
    if (asset == nullptr || asset->name.View() != templ.AssetName() ||
        asset->states.Size() != templ.States().Size() || asset->nodes.Size() != templ.NodeCount() ||
        asset->transitions.Size() != templ.Transitions().Size()) {
        return false;
    }

    for (usize index = 0; index < asset->states.Size(); ++index) {
        const StateTreeStateHandle handle{static_cast<uint16>(index)};
        const StateTreeRecordedAsset::State& state = asset->states[index];
        if (!state.defined || state.name.View() != templ.StateName(handle) ||
            state.id != templ.StateId(handle) || state.parent != templ.States()[index].parent) {
            return false;
        }
    }

    for (usize index = 0; index < asset->nodes.Size(); ++index) {
        const StateTreeRecordedAsset::Node& node = asset->nodes[index];
        const StateTreeRuntimeNode& source = templ.Node(index);
        if (!node.defined || node.name.View() != source.NodeName() || node.id != source.NodeId() ||
            node.kind != source.Kind() ||
            node.instanceType.IsEmpty() == source.InstanceTemplateIndex().IsValid()) {
            return false;
        }
    }

    for (usize index = 0; index < asset->transitions.Size(); ++index) {
        const StateTreeRecordedAsset::Transition& transition = asset->transitions[index];
        const StateTreeCompactTransition& source = templ.Transitions()[index];
        if (!transition.defined || transition.state != source.state ||
            transition.trigger != source.trigger || transition.priority != source.priority ||
            transition.id != templ.TransitionId(StateTreeIndex16{static_cast<uint16>(index)})) {
            return false;
        }
    }

    return true;
}

} // namespace

// 나란히 도는 tree까지, 관찰자가 받은 사건과 읽은 사건의 모든 칸이 같다.
TEST(StateTreeTrace_RoundTrip) {
    ParallelTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.a, StateTreeTransitionTrigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.EnterCondition(tree.b, "C", true).IsNull());
    SystemAllocator allocator;
    TraceRun trace(allocator);
    REQUIRE(trace.ready && StateTreeTraceRecorder::IsEnabled());
    ObjectRegistry& registry = tree.scene.registry;
    const ObjectAccessContext& access = tree.scene.access;
    StateTreeTraceRecorder recorder(allocator, &registry, access, &tree.names.dictionary);
    Tee tee(allocator, recorder);
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    REQUIRE(run.ready);
    const TraceOwner owner(registry, access, tree.host);
    run.context.SetObjectAccess(&owner);
    run.data.SetDebugObserver(&tee);
    run.data.SetDebugWorldTime(FirstTime);
    REQUIRE(run.Starts());
    const uint64 id = run.data.DebugId();
    run.data.SetDebugWorldTime(SecondTime);
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());

    StateTreeRecording recording(allocator);
    REQUIRE(trace.Read(allocator, recording));
    CHECK(recording.LostRecords() == 0 && !recording.IsTruncated());
    REQUIRE(recording.Instances().Size() == 2);
    CHECK(recording.Instances()[0].Instance() == id);
    CHECK(DefinesAll(recording, *run.data.Template()) && DefinesAll(recording, *run.asset));

    // 실행마다 받은 순서대로 있다.
    REQUIRE(!tee.events.IsEmpty());
    usize matched = 0;
    for (const StateTreeTimeline& timeline : recording.Instances()) {
        CHECK(recording.FindInstance(timeline.Instance()) == &timeline);
        usize next = 0;
        uint64 tick = 0;
        for (const Tee::Seen& seen : tee.events) {
            if (seen.instance != timeline.Instance()) {
                continue;
            }

            REQUIRE(next < timeline.Events().Size());
            const StateTreeRecordedEvent& event = timeline.Events()[next++];
            REQUIRE(SameEvent(event, seen.event) && seen.host == timeline.Host());
            CHECK(event.tick >= tick && event.value == StateTreeTraceValueResult::None);
            tick = event.tick;
            const Span<const StateTreeRecordedState> path = timeline.PathOf(event);
            for (uint32 index = 0; index < event.pathCount; ++index) {
                CHECK(path[index] == tee.path[seen.event.pathBegin + index]);
            }
        }

        CHECK(next == timeline.Events().Size());
        matched += next;
    }

    CHECK(matched == tee.events.Size());
    const StateTreeTimeline& host = recording.Instances()[0];
    const StateTreeTimeline& inner = recording.Instances()[1];
    CHECK(host.Host() == 0 && inner.Host() == id);
    CHECK(host.Asset() == run.data.Template()->Number() && inner.Asset() == run.asset->Number());
    CHECK(host.Owner() == tree.host);
    auto type = registry.AcquireType(access, tree.host);
    REQUIRE(type);
    CHECK(host.OwnerType() == type.Value().Name() && !host.OwnerType().IsEmpty());
}

// 도는 중에 켠 채널도 이름을 모두 담고, 세션이 바뀌면 다시 쓴다. 채널이 꺼져 있으면 기록이 없다.
TEST(StateTreeTrace_Definitions) {
    AssetTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    StateTreeTraceRecorder recorder(allocator);
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.data.SetDebugObserver(&recorder);
    CHECK(!StateTreeTraceRecorder::IsEnabled());
    const uint64 number = run.data.Template()->Number();
    CHECK(number != 0 && number != run.asset->Number());
    REQUIRE(run.Starts());
    const uint64 id = run.data.DebugId();
    for (int round = 0; round < 2; ++round) {
        TraceRun trace(allocator, false);
        REQUIRE(trace.ready);
        CHECK(run.Ticks("Root.Call.Fight.X"));
        REQUIRE(trace.Enable(StateTreeTraceLayout::ChannelName, true));
        CHECK(run.Ticks("Root.Call.Fight.X"));
        StateTreeRecording recording(allocator);
        REQUIRE(trace.Read(allocator, recording));
        CHECK(DefinesAll(recording, *run.data.Template()) && DefinesAll(recording, *run.asset));
        CHECK(recording.Assets().Size() == 2);
        REQUIRE(recording.Instances().Size() == 1);
        const StateTreeTimeline& timeline = recording.Instances()[0];
        CHECK(timeline.Instance() == id && timeline.Asset() == number);
        // 켠 뒤의 Tick 하나뿐이고, 그 앞에 지금 활성 경로가 있다.
        const Span<const StateTreeRecordedEvent> events = timeline.Events();
        REQUIRE(events.Size() > 1 && events[0].kind == Kind::ActiveStates);
        CHECK(PathIs(recording, timeline.PathOf(events[0]), "Root.Call.Fight.X"));
        CHECK(events[1].kind == Kind::Phase && events[1].phase == Phase::TickStateTree);
        CHECK(recording.MissingDefinitions() == 0 && recording.LostRecords() == 0);
    }

    TraceRun off(allocator, false);
    REQUIRE(off.ready);
    CHECK(run.Ticks("Root.Call.Fight.X"));
    StateTreeRecording none(allocator);
    REQUIRE(off.Read(allocator, none));
    CHECK(none.Assets().IsEmpty() && none.Instances().IsEmpty() && none.LostRecords() == 0);
    CHECK(none.FindAsset(1) == nullptr && none.FindInstance(id) == nullptr);
    CHECK(none.StateName(1, StateTreeStateHandle{0}).IsEmpty());
    CHECK(run.Stops());
}

// World 시각이 같은 사건이 한 프레임이고, 프레임은 사건을 빈틈 없이 나눈다.
TEST(StateTreeTrace_Frames) {
    TraceTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    TraceRun trace(allocator);
    REQUIRE(trace.ready);
    StateTreeTraceRecorder recorder(allocator);
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.data.SetDebugObserver(&recorder);
    run.data.SetDebugWorldTime(FirstTime);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
    run.data.SetDebugWorldTime(SecondTime);
    REQUIRE(run.context.Tick(Step) == Status::Running);
    REQUIRE(run.context.Stop() == Status::Stopped);

    StateTreeRecording recording(allocator);
    REQUIRE(trace.Read(allocator, recording) && recording.Instances().Size() == 1);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    const Span<const StateTreeRecordedFrame> frames = timeline.Frames();
    REQUIRE(frames.Size() == 2);
    CHECK(frames[0].worldTime == FirstTime && frames[1].worldTime == SecondTime);
    CHECK(frames[0].firstEvent == 0 && frames[0].eventCount != 0);
    CHECK(frames[1].firstEvent == frames[0].eventCount);
    CHECK(frames[1].firstEvent + frames[1].eventCount == timeline.Events().Size());

    // 시작, B로 간 전환, 멈춤이다.
    const Span<const uint32> changes = timeline.PathChanges();
    REQUIRE(changes.Size() == 3);
    const StringView leaves[] = {"A", "B"};
    for (usize index = 0; index < 2; ++index) {
        const StateTreeRecordedEvent& event = timeline.Events()[changes[index]];
        const Span<const StateTreeRecordedState> path = timeline.PathOf(event);
        REQUIRE(event.kind == Kind::ActiveStates && path.Size() == 2);
        CHECK(recording.StateName(path[0].asset, path[0].state) == "Root");
        CHECK(recording.StateName(path[1].asset, path[1].state) == leaves[index]);
    }

    CHECK(timeline.PathOf(timeline.Events()[changes[2]]).IsEmpty());
}

// 어디서 잘린 파일이든 앞부분을 읽고, 바뀐 byte는 멈추게 하지 않는다.
TEST(StateTreeTrace_Truncated) {
    TraceTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    TraceRun trace(allocator, true, true);
    REQUIRE(trace.ready);
    StateTreeTraceRecorder recorder(allocator, &tree.scene.registry, tree.scene.access);
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.data.SetDebugObserver(&recorder);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(run.context.Tick(Step) == Status::Running);
    REQUIRE(run.context.Stop() == Status::Stopped);
    StateTreeRecording whole(allocator);
    REQUIRE(trace.Read(allocator, whole) && whole.Instances().Size() == 1);
    const usize total = whole.Instances()[0].Events().Size();
    REQUIRE(total != 0 && !whole.IsTruncated());

    const Span<const uint8> bytes = trace.output.bytes.View();
    usize last = 0;
    uint32 cut = 0;
    for (usize size = 0; size < bytes.Size(); size += CutStride) {
        TraceStreamDecoder decoder(allocator);
        // 머리가 잘린 파일은 trace가 아니다.
        if (!decoder.Decode(Span<const uint8>(bytes.Data(), size))) {
            continue;
        }

        StateTreeRecording recording(allocator);
        REQUIRE(recording.Read(decoder));
        const usize events =
            recording.Instances().IsEmpty() ? 0 : recording.Instances()[0].Events().Size();
        CHECK(events >= last && events <= total);
        last = events;
        cut += recording.IsTruncated() ? 1 : 0;
    }

    CHECK(cut != 0);

    Array<uint8> damaged(allocator);
    REQUIRE(damaged.TryAppend(bytes));
    for (usize at = 0; at < damaged.Size(); at += FlipStride) {
        damaged[at] ^= FlippedBits;
        TraceStreamDecoder decoder(allocator);
        if (decoder.Decode(damaged.View())) {
            StateTreeRecording recording(allocator);
            CHECK(recording.Read(decoder));
            for (const StateTreeTimeline& timeline : recording.Instances()) {
                for (const StateTreeRecordedEvent& event : timeline.Events()) {
                    StringBuilder<256> text(allocator);
                    CHECK(DescribeStateTreeEvent(recording, timeline, event, text));
                }
            }
        }

        damaged[at] ^= FlippedBits;
    }
}

} // namespace state_tree_trace_tests_file

} // namespace rocks::test
#endif
