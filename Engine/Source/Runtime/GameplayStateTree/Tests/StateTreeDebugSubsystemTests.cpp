#include "BtRunStateTreeTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <GameplayStateTree/StateTreeDebugSubsystem.h>
#include <StateTree/Tests/StateTreeTraceTestSupport.h>
#include <StateTreeDebug/StateTreeRecorder.h>

// World의 StateTree 실행 사건을 듣는 시험이다(Docs/Design/StateTree 14.7절, SR8c): 컴포넌트,
// behavior tree의 task, 듣는 쪽 여럿, 채널만 켠 trace, 노드 안에서 멈추기, World가 끝날 때.
#if !ROCKS_BUILD_RELEASE
namespace rocks::test {

namespace state_tree_debug_subsystem_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using state_tree_trace_test::PathIs;
using state_tree_trace_test::TraceRun;
using Status = StateTreeRunStatus;

constexpr uint32 FewFrames = 3;

// game이 만드는 World에 StateTreeDebugSubsystem을 넣는다.
struct DebugSubsystemTypes {
    explicit DebugSubsystemTypes(GameInstanceConfig& game) noexcept {
        game.worldSubsystems = Span<const WorldSubsystemType>(types);
    }

    WorldSubsystemType types[1] = {StateTreeDebugSubsystem::Type()};
};

// 사는 동안 듣는다. World보다 먼저 사라져야 한다.
class Listening {
public:
    Listening(World& world, StateTreeDebugObserver& observer) noexcept
        : subsystem_(world.GetSubsystem<StateTreeDebugSubsystem>()), observer_(observer) {
        ready = subsystem_ != nullptr && subsystem_->AddObserver(observer).IsOk();
    }

    ~Listening() {
        Stop();
    }

    void Stop() noexcept {
        if (subsystem_ != nullptr) {
            subsystem_->RemoveObserver(observer_);
        }
    }

    bool ready = false;

private:
    StateTreeDebugSubsystem* subsystem_;
    StateTreeDebugObserver& observer_;
};

// 받은 사건과 실행의 시작을 센다.
class EventCounter final : public StateTreeDebugObserver {
public:
    void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept override {
        ++events;
        if (event.kind == StateTreeDebugEventKind::Instance &&
            event.type == StateTreeDebugEventType::Push) {
            ++pushes;
        }
    }

    uint32 events = 0;
    uint32 pushes = 0;
};

// Root[T]를 돌리는 컴포넌트와 World다.
struct ListenedScene : BrainScene<> {
    ListenedScene() noexcept : types(game.game) {
        ready = tree.ready && !tree.Task(tree.root, "T").IsNull() && Open() && Set();
    }

    DebugSubsystemTypes types;
    bool ready = false;
};

} // namespace

// 컴포넌트의 시작부터 멈춤까지 받고, 사건마다 그때의 게임 시각이 있다.
TEST(StateTreeDebugSubsystem_Components) {
    ListenedScene scene;
    REQUIRE(scene.ready);
    World& world = scene.game.Current();
    StateTreeRecorder recorder(scene.game.allocator, &world.Objects(), world.Access(),
                               world.Tags());
    Listening listening(world, recorder);
    REQUIRE(listening.ready);
    scene.Start();
    scene.Frames(FewFrames);
    REQUIRE(scene.Running() && scene.Send());
    scene.Stop();

    const StateTreeRecording& recording = recorder.Recording();
    REQUIRE(recording.Instances().Size() == 1 && recording.LostRecords() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    CHECK(timeline.Owner() == scene.actor && !timeline.OwnerType().IsEmpty());
    CHECK(!timeline.IsRunning() && recording.LastWorldTime() == world.Clock().GameTimeSeconds());
    // 시작한 때와 프레임마다의 Tick이다. 보내기와 멈춤은 마지막 프레임의 시각이다.
    const Span<const StateTreeRecordedFrame> frames = timeline.Frames();
    REQUIRE(frames.Size() == FewFrames + 1);
    for (usize index = 1; index < frames.Size(); ++index) {
        CHECK(frames[index].worldTime > frames[index - 1].worldTime);
    }

    const Span<const uint32> changes = timeline.PathChanges();
    REQUIRE(changes.Size() == 2);
    CHECK(PathIs(recording, timeline.PathOf(timeline.Events()[changes[0]]), "Root"));
    CHECK(timeline.PathOf(timeline.Events()[changes[1]]).IsEmpty());
    uint32 sent = 0;
    for (const StateTreeRecordedEvent& event : timeline.Events()) {
        sent += event.kind == StateTreeDebugEventKind::EventSent ? 1 : 0;
    }

    CHECK(sent == 1);
}

// behavior tree의 task가 돌리는 tree도 받는다.
TEST(StateTreeDebugSubsystem_BehaviorTree) {
    RunScene scene;
    const DebugSubsystemTypes types(scene.world.game);
    REQUIRE(scene.ready && scene.AddRun() != nullptr);
    scene.task->tickResult = Status::Succeeded;
    scene.task->ticksBeforeResult = FewFrames;
    REQUIRE(scene.world.Start());
    World& world = scene.world.Current();
    StateTreeRecorder recorder(scene.world.allocator, &world.Objects(), world.Access(),
                               world.Tags());
    Listening listening(world, recorder);
    REQUIRE(listening.ready && scene.Start() && scene.Reaches("Next"));

    const StateTreeRecording& recording = recorder.Recording();
    REQUIRE(recording.Instances().Size() == 1);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    const auto owner = world.With<BehaviorTreeComponent>(
        scene.brain, [](BehaviorTreeComponent& value) noexcept { return value.GetOwner(); });
    CHECK(owner && timeline.Owner() == owner.Value());
    REQUIRE(!timeline.IsRunning() && timeline.Frames().Size() > 1);
    const StateTreeRecordedEvent& last = timeline.Events()[timeline.Events().Size() - 1];
    CHECK(last.status == Status::Succeeded && last.worldTime > timeline.Events()[0].worldTime);
}

// 도는 중에 더한 쪽도 실행의 시작부터 알고, 듣는 쪽이 없으면 아무것도 받지 않는다.
TEST(StateTreeDebugSubsystem_Observers) {
    ListenedScene scene;
    REQUIRE(scene.ready);
    World& world = scene.game.Current();
    scene.Start();
    scene.Frames(1);
    EventCounter first;
    EventCounter second;
    Listening firstListening(world, first);
    // 두 번 더해도 한 번만 받는다.
    Listening again(world, first);
    REQUIRE(firstListening.ready && again.ready);
    scene.Frames(1);
    CHECK(first.pushes == 1 && first.events > 1);
    scene.Frames(1);
    CHECK(first.pushes == 1);

    // 새로 듣는 쪽이 생기면 모두에게 다시 알린다.
    Listening secondListening(world, second);
    REQUIRE(secondListening.ready);
    scene.Frames(1);
    CHECK(first.pushes == 2 && second.pushes == 1);
    scene.Frames(1);
    CHECK(first.pushes == 2 && second.pushes == 1);

    // 빠지는 것은 남은 쪽에 다시 알릴 일이 아니다.
    firstListening.Stop();
    const uint32 firstEvents = first.events;
    const uint32 secondEvents = second.events;
    scene.Frames(1);
    CHECK(first.events == firstEvents && second.events > secondEvents && second.pushes == 1);
    secondListening.Stop();
    const uint32 stopped = second.events;
    scene.Frames(1);
    CHECK(second.events == stopped && scene.Running());
    scene.Stop();
    CHECK(second.events == stopped);
}

// 노드가 event를 보내고 자기 tree를 멈춰도 사건은 이어지고 끝까지 온다.
TEST(StateTreeDebugSubsystem_CallsFromNodes) {
    BrainScene<> scene;
    const DebugSubsystemTypes types(scene.game.game);
    ActionAt action(TestCall::Tick, [&](StateTreeExecutionContext&) noexcept {
        CHECK(scene.Send());
        scene.Stop();
    });
    ProbeTask* const task = scene.tree.Get<ProbeTask>(scene.tree.Task(scene.tree.root, "T"));
    REQUIRE(task != nullptr);
    task->callback = &action;
    REQUIRE(scene.Open() && scene.Set());
    World& world = scene.game.Current();
    StateTreeRecorder recorder(scene.game.allocator, &world.Objects(), world.Access(),
                               world.Tags());
    Listening listening(world, recorder);
    REQUIRE(listening.ready);
    scene.Frames(FewFrames);
    REQUIRE(action.Done() && !scene.Running());
    const StateTreeRecording& recording = recorder.Recording();
    REQUIRE(recording.Instances().Size() == 1 && recording.LostRecords() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    const Span<const StateTreeRecordedEvent> events = timeline.Events();
    CHECK(!timeline.IsRunning() && events[events.Size() - 1].status == Status::Stopped);
    CHECK(timeline.PathAfter(static_cast<uint32>(events.Size())).IsEmpty());
    uint32 sent = 0;
    for (const StateTreeRecordedEvent& event : events) {
        sent += event.kind == StateTreeDebugEventKind::EventSent ? 1 : 0;
    }

    CHECK(sent == 1);
}

// 듣는 채로 World가 끝나면 멈춘 것까지 받는다. 기록은 World 뒤에도 볼 수 있다.
TEST(StateTreeDebugSubsystem_WorldEnds) {
    SystemAllocator allocator;
    UniquePtr<StateTreeRecorder> recorder;
    ListenedScene scene;
    REQUIRE(scene.ready);
    World& world = scene.game.Current();
    auto made = UniquePtr<StateTreeRecorder>::TryMake(allocator, allocator, &world.Objects(),
                                                      world.Access(), world.Tags());
    REQUIRE(made);
    recorder = Move(made.Value());
    auto* const subsystem = world.GetSubsystem<StateTreeDebugSubsystem>();
    REQUIRE(subsystem != nullptr && subsystem->AddObserver(*recorder));
    scene.Start();
    scene.Frames(FewFrames);
    REQUIRE(scene.Running() && scene.game.engine->Shutdown());
    scene.game.engine.Reset();
    const StateTreeRecording& recording = recorder->Recording();
    REQUIRE(recording.Instances().Size() == 1 && recording.LostRecords() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    CHECK(!timeline.IsRunning() && !timeline.OwnerType().IsEmpty());
    REQUIRE(timeline.PathChanges().Size() == 2);
    CHECK(PathIs(recording, timeline.PathOf(timeline.Events()[timeline.PathChanges()[0]]), "Root"));
}

// 듣는 쪽이 없어도 채널만 켜면 도는 tree가 trace에 남는다.
TEST(StateTreeDebugSubsystem_Trace) {
    ListenedScene scene;
    REQUIRE(scene.ready);
    scene.Start();
    scene.Frames(1);
    TraceRun trace(scene.game.allocator, false);
    REQUIRE(trace.ready);
    scene.Frames(1);
    REQUIRE(trace.Enable(StateTreeTraceLayout::ChannelName, true));
    scene.Frames(FewFrames);
    REQUIRE(trace.Enable(StateTreeTraceLayout::ChannelName, false));
    scene.Frames(1);
    StateTreeRecording recording(scene.game.allocator);
    REQUIRE(trace.Read(scene.game.allocator, recording) && recording.Instances().Size() == 1);
    CHECK(recording.LostRecords() == 0 && recording.MissingDefinitions() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    CHECK(timeline.Owner() == scene.actor && !timeline.OwnerType().IsEmpty());
    CHECK(timeline.Frames().Size() == FewFrames);
    REQUIRE(!timeline.PathChanges().IsEmpty() && timeline.IsRunning());
    CHECK(PathIs(recording, timeline.PathOf(timeline.Events()[timeline.PathChanges()[0]]), "Root"));
    scene.Stop();
}

} // namespace state_tree_debug_subsystem_tests_file

} // namespace rocks::test
#endif
