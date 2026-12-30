#include "StateTreeEventTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/StateTreeRandomDuration.h>

// 전환 지연 실행 시험이다(Docs/Design/StateTree 9.11절, SR3b): 남은 시간과 만료, 상태 수명,
// 우선순위, 붙잡은 event, 실행 난수, 할당 실패. 시간은 이진 소수(0.25초 Tick)로 정확히 떨어진다.
namespace rocks::test {

namespace state_tree_delay_tests_file {

namespace {

using namespace state_tree_event_test;
using Behavior = StateTreeStateSelectionBehavior;
using Priority = StateTreeTransitionPriority;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr float Step = 0.25f;
constexpr float Delay = 0.5f;
constexpr uint64 Seed = 0x5352336200000002ull;
constexpr const char* CantStoreError =
    "State Tree ({Asset}) delayed transition from '{State}' can't be stored: {Code}";

// Root(task RT){A(task AT), B, C}다. A에서 시작한다.
struct DelayTree : EventScene {
    DelayTree() noexcept {
        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        c = Child(root, "C");
        const ObjectHandle rootTask = Task(root, "RT");
        task = Task(a, "AT");
        ready = Ready() && !c.IsNull() && !rootTask.IsNull() && !task.IsNull();
    }

    // transition에 지연을 켠다.
    ObjectHandle Delayed(ObjectHandle transition, float duration = Delay,
                         float variance = 0.0f) noexcept {
        StateTreeTransition* data = Get<StateTreeTransition>(transition);
        if (data == nullptr) {
            return {};
        }

        data->delayTransition = true;
        data->delayDuration = duration;
        data->delayRandomVariance = variance;
        return transition;
    }

    static StateTreeEventDesc Valued(const Guid& tag, bool consume = true) noexcept {
        return EventDesc(tag, GeneratedType<TestContextValue>::Id(), consume);
    }

    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    ObjectHandle c;
    ObjectHandle task;
    bool ready = false;
};

// 시작해 둔 실행 하나다.
struct DelayRun : ExecRun {
    explicit DelayRun(DelayTree& tree, const StateTreeStartParameters& parameters = {}) noexcept
        : ExecRun(tree.Build(), tree.scene.env.allocator, &tree.names.dictionary) {
        started = ready && context.Start(parameters) == Status::Running;
    }

    // Tick한 뒤 활성 경로가 path이고 기다리는 전환이 waiting개인지다.
    bool Ticks(StringView path, usize waiting, float deltaTime = Step) noexcept {
        return context.Tick(deltaTime) == Status::Running && ActiveIs(path) &&
               data.DelayedTransitions().Size() == waiting;
    }

    float TimeLeft(usize index = 0) const noexcept {
        return data.DelayedTransitions()[index].timeLeft;
    }

    bool started = false;
};

} // namespace

// 지연을 시작한 Tick 다음부터 시간이 줄고, 다 되면 condition을 다시 보지 않고 전환한다(UE
// Transition.Delay). 기다리는 동안에는 condition을 Tick마다 평가한다.
TEST(StateTreeDelay_TickExpires) {
    DelayTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle transition = tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b));
    // X는 AT의 첫 Tick(value 1)에만 참이다.
    const ObjectHandle condition = tree.TransitionCondition(transition, "X", true);
    REQUIRE(!condition.IsNull());
    tree.Get<ProbeTask>(tree.task)->instance.value = 0;
    tree.Get<ProbeCondition>(condition)->compareValue = true;
    tree.Get<ProbeCondition>(condition)->expectedValue = 1;
    const StateTreeBindingSegment value[] = {ProbeField(tree, "value")};
    REQUIRE(BindPath(tree, IdOf<ProbeTask>(tree, tree.task), Segments(value),
                     IdOf<ProbeCondition>(tree, condition), Segments(value)));
    DelayRun run(tree);
    REQUIRE(run.started);
    CHECK(run.data.DelayedTransitions().IsEmpty());
    tree.log.Clear();
    REQUIRE(run.Ticks("Root.A", 1));
    CHECK(run.TimeLeft() == Delay);
    REQUIRE(run.Ticks("Root.A", 1));
    CHECK(run.TimeLeft() == Delay - Step);
    CHECK(run.Ticks("Root.B", 0));
    CHECK(ValuesAre(tree.log, "X", TestCall::TestCondition, 1, 2));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 남은 시간은 task Tick보다 먼저 줄인다. 전역 task도 줄어든 값을 본다.
TEST(StateTreeDelay_TickAdvancesFirst) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b)).IsNull());
    const StateTreeInstanceData* data = nullptr;
    float seen = 0.0f;
    CallbackOf onTick(
        [&](StateTreeExecutionContext&, const StateTreeRuntimeNode&, TestCall call) noexcept {
            if (call == TestCall::Tick && !data->DelayedTransitions().IsEmpty()) {
                seen = data->DelayedTransitions()[0].timeLeft;
            }
        });
    const ObjectHandle global = tree.Task(ObjectHandle{}, "GT");
    REQUIRE(!global.IsNull());
    tree.Get<ProbeTask>(global)->callback = &onTick;
    DelayRun run(tree);
    data = &run.data;
    REQUIRE(run.started);
    REQUIRE(run.Ticks("Root.A", 1));
    CHECK(seen == 0.0f);
    REQUIRE(run.Ticks("Root.A", 1));
    CHECK(seen == Delay - Step);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 켰지만 값이 0인 지연은 없는 것이다(UE Transition.DelayZero).
TEST(StateTreeDelay_TickZero) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode)), 0.0f).IsNull());
    DelayRun run(tree);
    REQUIRE(run.started);
    REQUIRE(Send(tree, run.context, tree.mode, 1));
    CHECK(run.Ticks("Root.B", 0));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 음수 deltaTime은 0이고, 판정만 하는 호출은 시간을 흘리지 않는다.
TEST(StateTreeDelay_TickTimeFlow) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b)).IsNull());
    DelayRun run(tree);
    REQUIRE(run.started);
    REQUIRE(run.Ticks("Root.A", 1));
    REQUIRE(run.Ticks("Root.A", 1, -4.0f));
    CHECK(run.TimeLeft() == Delay);
    for (uint32 count = 0; count < 3; ++count) {
        CHECK(run.context.TickTriggerTransitions() == Status::Running);
    }

    REQUIRE(run.data.DelayedTransitions().Size() == 1);
    CHECK(run.TimeLeft() == Delay);
    CHECK(run.context.TickUpdateTasks(1.0f) == Status::Running);
    CHECK(run.ActiveIs("Root.A") && run.TimeLeft() == Delay - 1.0f);
    CHECK(run.context.TickTriggerTransitions() == Status::Running);
    CHECK(run.ActiveIs("Root.B") && run.data.DelayedTransitions().IsEmpty());
    CHECK(run.context.Stop() == Status::Stopped);
}

// 시간이 다 된 요청이 실패하면 그 칸은 사라지고, 같은 판정에서 지연을 새로 시작한다.
TEST(StateTreeDelay_TickRestartsAfterFailure) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b)).IsNull());
    REQUIRE(!tree.EnterCondition(tree.b, "No", false).IsNull());
    DelayRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    REQUIRE(run.Ticks("Root.A", 1) && run.Ticks("Root.A", 1));
    CHECK(tree.log.Count("No", TestCall::TestCondition) == 0);
    REQUIRE(run.Ticks("Root.A", 1));
    CHECK(tree.log.Count("No", TestCall::TestCondition) == 1);
    CHECK(run.TimeLeft() == Delay);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 전환을 가진 상태가 활성에서 빠지면 취소한다. 같은 상태로 새로 들어가면 처음부터 기다린다.
TEST(StateTreeDelay_LifetimeExit) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b)).IsNull());
    REQUIRE(!OnEvent(tree, tree.a, tree.c, EventDesc(tree.other)).IsNull());
    const ObjectHandle again = OnEvent(tree, tree.a, tree.a, EventDesc(tree.mode));
    REQUIRE(!again.IsNull());
    tree.Get<StateTreeTransition>(again)->reactivateTargetState =
        StateTreeTransitionChangeTypeRules::ForceChanged;
    DelayRun run(tree);
    REQUIRE(run.started);
    REQUIRE(run.Ticks("Root.A", 1) && run.Ticks("Root.A", 1));
    REQUIRE(Send(tree, run.context, tree.mode, 1));
    // 남은 시간은 0.25초라 이 Tick에 다 된다. 먼저 있는 지연 전환이 이긴다.
    REQUIRE(run.Ticks("Root.B", 0));
    CHECK(run.context.Stop() == Status::Stopped);

    DelayRun second(tree);
    REQUIRE(second.started);
    REQUIRE(second.Ticks("Root.A", 1));
    REQUIRE(Send(tree, second.context, tree.mode, 1));
    REQUIRE(second.Ticks("Root.A", 0));
    REQUIRE(second.Ticks("Root.A", 1));
    CHECK(second.TimeLeft() == Delay);
    REQUIRE(Send(tree, second.context, tree.other, 1));
    CHECK(second.Ticks("Root.C", 0));
    CHECK(second.context.Stop() == Status::Stopped);
}

// 자식만 바뀌고 남는 부모의 지연은 이어진다.
TEST(StateTreeDelay_LifetimeSustainedParent) {
    DelayTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle k1 = tree.Child(tree.b, "K1");
    const ObjectHandle k2 = tree.Child(tree.b, "K2");
    REQUIRE(!k1.IsNull() && !k2.IsNull());
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.Delayed(tree.Goto(tree.b, Trigger::OnTick, tree.c)).IsNull());
    REQUIRE(!OnEvent(tree, k1, k2, EventDesc(tree.mode)).IsNull());
    DelayRun run(tree);
    REQUIRE(run.started);
    REQUIRE(run.Ticks("Root.B.K1", 0));
    REQUIRE(run.Ticks("Root.B.K1", 1));
    REQUIRE(Send(tree, run.context, tree.mode, 1));
    REQUIRE(run.Ticks("Root.B.K2", 1));
    CHECK(run.TimeLeft() == Delay - Step);
    CHECK(run.Ticks("Root.C", 0));
    CHECK(run.context.Stop() == Status::Stopped);
}

// Stop과 Start가 비운다. 붙잡은 event도 놓는다.
TEST(StateTreeDelay_LifetimeStopStart) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode))).IsNull());
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    {
        ExecRun run(tree.Build(), allocator, &tree.names.dictionary);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        for (const bool stop : {true, false}) {
            REQUIRE(Send(tree, run.context, tree.mode, 1));
            REQUIRE(run.context.Tick(Step) == Status::Running);
            REQUIRE(run.data.DelayedTransitions().Size() == 1);
            CHECK(run.data.DelayedTransitions()[0].event.Get() != nullptr);
            if (stop) {
                CHECK(run.context.Stop() == Status::Stopped);
                CHECK(run.data.DelayedTransitions().IsEmpty());
            }

            REQUIRE(run.context.Start() == Status::Running);
            CHECK(run.data.DelayedTransitions().IsEmpty());
        }

        CHECK(run.context.Tick(1.0f) == Status::Running);
        CHECK(run.ActiveIs("Root.A"));
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

// 같은 판정의 더 높은 우선순위가 이기면, 상태를 떠나지 않았어도 다 된 칸은 사라지고 다음 판정에서
// 처음부터 기다린다.
TEST(StateTreeDelay_PriorityMasked) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!OnEvent(tree, tree.a, ObjectHandle{}, EventDesc(tree.mode), Priority::High).IsNull());
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b)).IsNull());
    DelayRun run(tree);
    REQUIRE(run.started);
    REQUIRE(run.Ticks("Root.A", 1) && run.Ticks("Root.A", 1));
    REQUIRE(Send(tree, run.context, tree.mode, 1));
    REQUIRE(run.Ticks("Root.A", 0));
    REQUIRE(run.Ticks("Root.A", 1));
    CHECK(run.TimeLeft() == Delay);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 같이 다 된 전환은 우선순위가 높은 쪽이 이긴다.
TEST(StateTreeDelay_PriorityBothExpire) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b)).IsNull());
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.c, Priority::High)).IsNull());
    DelayRun run(tree);
    REQUIRE(run.started);
    REQUIRE(run.Ticks("Root.A", 2) && run.Ticks("Root.A", 2));
    CHECK(run.Ticks("Root.C", 0));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 붙잡은 event는 대기열이 빈 뒤에도 대상 상태의 필요 event로 쓰인다. 기다리는 동안 event가 더 오지
// 않아도 판정한다.
TEST(StateTreeDelay_EventCaptured) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(OnEvent(tree, tree.a, tree.b, DelayTree::Valued(tree.mode))).IsNull());
    const ObjectHandle target = tree.Task(tree.b, "BT");
    REQUIRE(RequireEvent(tree, tree.b, DelayTree::Valued(tree.mode)));
    REQUIRE(FeedProbe<ProbeTask>(tree, StateId(tree, tree.b), target));
    // 지연을 시작하는 것은 event를 소비하지 않는다.
    REQUIRE(RecordRemaining(tree, tree.a, "Left", tree.mode));
    DelayRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    REQUIRE(Send(tree, run.context, tree.mode, 7));
    REQUIRE(run.Ticks("Root.A", 1));
    CHECK(!run.data.Events().HasEvents());
    CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 7));
    REQUIRE(run.Ticks("Root.A", 1));
    CHECK(run.Ticks("Root.B", 0));
    CHECK(ValuesAre(tree.log, "BT", TestCall::EnterState, 7));
    CHECK(run.context.Stop() == Status::Stopped);
}

// event마다 따로 기다리고, 다 되면 넣은 순서로 시도해 처음 되는 것을 쓴다.
TEST(StateTreeDelay_EventEach) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(OnEvent(tree, tree.a, tree.b, DelayTree::Valued(tree.mode))).IsNull());
    const ObjectHandle target = tree.Task(tree.b, "BT");
    const ObjectHandle condition = tree.EnterCondition(tree.b, "BC", true);
    REQUIRE(RequireEvent(tree, tree.b, DelayTree::Valued(tree.mode)));
    REQUIRE(FeedProbe<ProbeTask>(tree, StateId(tree, tree.b), target));
    REQUIRE(FeedProbe<ProbeCondition>(tree, StateId(tree, tree.b), condition));
    tree.Get<ProbeCondition>(condition)->compareValue = true;
    tree.Get<ProbeCondition>(condition)->expectedValue = 2;
    DelayRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    REQUIRE(Send(tree, run.context, tree.mode, 1) && Send(tree, run.context, tree.mode, 2));
    REQUIRE(run.Ticks("Root.A", 2));
    REQUIRE(Send(tree, run.context, tree.mode, 3));
    REQUIRE(run.Ticks("Root.A", 3));
    CHECK(run.TimeLeft(0) == Delay - Step && run.TimeLeft(2) == Delay);
    CHECK(run.Ticks("Root.B", 0));
    CHECK(ValuesAre(tree.log, "BC", TestCall::TestCondition, 1, 2));
    CHECK(ValuesAre(tree.log, "BT", TestCall::EnterState, 2));
    CHECK(run.context.Stop() == Status::Stopped);
}

// TryFollowTransitions는 지연 전환을 따라가지 않는다.
TEST(StateTreeDelay_FollowSkipsDelayed) {
    DelayTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle follow = tree.Child(tree.root, "F");
    REQUIRE(!follow.IsNull());
    tree.Get<StateTreeState>(follow)->selectionBehavior = Behavior::TryFollowTransitions;
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, follow).IsNull());
    REQUIRE(!tree.Delayed(tree.Goto(follow, Trigger::OnTick, tree.b, Priority::High)).IsNull());
    REQUIRE(!tree.Goto(follow, Trigger::OnTick, tree.c).IsNull());
    DelayRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.C", 0));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 편차는 시작 인자의 seed에서 나온다. Start마다 처음부터 다시 뽑고, 주지 않으면 고정 seed다.
TEST(StateTreeDelay_RandomSeed) {
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b), 100.0f, 50.0f).IsNull());
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.c), 100.0f, 50.0f).IsNull());
    StateTreeRandomDuration duration;
    duration.Set(100.0f, 50.0f);
    for (const uint64 seed : {Seed, Seed + 1, StateTreeDefaultRandomSeed}) {
        RandomStream expected(seed);
        const float first = duration.Draw(expected);
        const float second = duration.Draw(expected);
        StateTreeStartParameters parameters;
        if (seed != StateTreeDefaultRandomSeed) {
            parameters.randomSeed = seed;
        }

        DelayRun run(tree, parameters);
        REQUIRE(run.started);
        for (uint32 start = 0; start < 2; ++start) {
            REQUIRE(run.Ticks("Root.A", 2));
            CHECK(run.TimeLeft(0) == first && run.TimeLeft(1) == second);
            REQUIRE(run.context.Start(parameters) == Status::Running);
        }

        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 뽑은 시간이 0이면 기다리지 않고 바로 전환한다.
TEST(StateTreeDelay_RandomZero) {
    constexpr uint64 SeedCount = 32;
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b), 0.0f, 0.01f).IsNull());
    StateTreeRandomDuration duration;
    duration.Set(0.0f, 0.01f);
    uint32 immediate = 0;
    for (uint64 seed = 0; seed < SeedCount; ++seed) {
        RandomStream expected(seed);
        const bool zero = duration.Draw(expected) == 0.0f;
        immediate += zero ? 1 : 0;
        StateTreeStartParameters parameters;
        parameters.randomSeed = seed;
        DelayRun run(tree, parameters);
        REQUIRE(run.started);
        CHECK(zero ? run.Ticks("Root.B", 0) : run.Ticks("Root.A", 1));
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(immediate != 0 && immediate != SeedCount);
}

// 칸을 만들지 못하면 Error 뒤 그 지연만 버린다. 바로 전환하지 않고, 다음 판정에서 다시 시작한다.
TEST(StateTreeDelay_AllocationFailure) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    DelayTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Delayed(tree.Goto(tree.a, Trigger::OnTick, tree.b)).IsNull());
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    {
        ExecRun run(tree.Build(), allocator, &tree.names.dictionary);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        allocator.FailOnce(1);
        CHECK(run.context.Tick(Step) == Status::Running);
        allocator.FailFrom(0);
        CHECK(logs.Count(LogLevel::Error, CantStoreError) == 1);
        CHECK(run.ActiveIs("Root.A") && run.data.DelayedTransitions().IsEmpty());
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(run.ActiveIs("Root.A") && run.data.DelayedTransitions().Size() == 1);
        CHECK(logs.Count(LogLevel::Error, CantStoreError) == 1);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

} // namespace state_tree_delay_tests_file

} // namespace rocks::test
