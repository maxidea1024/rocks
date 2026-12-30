#include "StateTreeDelegateTestSupport.h"

#include <Base/InitializerList.h>

// OnDelegate 전환과 task 끝남 알리기 실행 시험이다(Docs/Design/StateTree 9.12절, SR3c).
namespace rocks::test {

namespace state_tree_delegate_transition_tests_file {

namespace {

using namespace state_tree_delegate_test;
using Completion = StateTreeTaskCompletionCondition;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

// 한 Tick의 판정 반복 상한이다(4.7절 3).
constexpr uint32 MaxIterations = 5;

// Root(task RT){A, B, C}다. RT는 broadcast가 참일 때 정한 콜백에서 first를 알린다.
struct TransitionTree : DelegateScene {
    TransitionTree() noexcept : source(Broadcasting{this}) {
        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        c = Child(root, "C");
        task = Add(root, "RT", &source);
        ready = Ready() && !c.IsNull() && task != Guid{};
    }

    struct Broadcasting {
        TransitionTree* tree;

        void operator()(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                        TestCall call) const noexcept {
            if (tree->broadcast && call == TestCall::Tick) {
                context.BroadcastDelegate(DelegatesOf(context, node).first);
            }
        }
    };

    CallbackOf<Broadcasting> source;
    bool broadcast = false;
    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    ObjectHandle c;
    Guid task;
    bool ready = false;
};

} // namespace

// 알린 Tick에 전환한다. 듣는 전환이 활성이 아닐 때 알린 것은 남지 않는다.
TEST(StateTreeDelegate_Transition) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    REQUIRE(tree.Hear(tree.OnDelegate(tree.a, tree.b), tree.task, "first"));
    const ObjectHandle back = tree.Goto(tree.b, Trigger::OnTick, tree.a);
    const ObjectHandle condition = tree.TransitionCondition(back, "Back", true);
    REQUIRE(!condition.IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.A") && run.Ticks("Root.A"));
    tree.broadcast = true;
    CHECK(run.Ticks("Root.B"));
    // B에서 알리고 A로 돌아간다. A의 전환은 알릴 때 활성이 아니었다.
    CHECK(run.Ticks("Root.A"));
    tree.broadcast = false;
    CHECK(run.Ticks("Root.A"));
    CHECK(run.Stops());
}

// 알림은 판정 한 번에만 쓴다. condition이 거부하면 사라진다. 꺼진 전환은 듣지 않는다.
TEST(StateTreeDelegate_TransitionOnce) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle rejected = tree.OnDelegate(tree.a, tree.b);
    const ObjectHandle disabled = tree.OnDelegate(tree.a, tree.c);
    REQUIRE(tree.Hear(rejected, tree.task, "first") && tree.Hear(disabled, tree.task, "first"));
    REQUIRE(!tree.TransitionCondition(rejected, "X", false).IsNull());
    tree.Get<StateTreeTransition>(disabled)->transitionEnabled = false;
    DelegateRun run(tree);
    REQUIRE(run.started);
    tree.broadcast = true;
    CHECK(run.Ticks("Root.A"));
    CHECK(tree.log.Count("X", TestCall::TestCondition) == 1);
    tree.broadcast = false;
    CHECK(run.Ticks("Root.A") && run.Ticks("Root.A"));
    CHECK(tree.log.Count("X", TestCall::TestCondition) == 1);
    CHECK(run.Stops());
}

// 부모 상태의 전환이 자식 상태의 task를 듣는다.
TEST(StateTreeDelegate_TransitionParent) {
    DelegateScene tree;
    REQUIRE(tree.Ready());
    CallbackOf source([](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                         TestCall call) noexcept {
        if (call == TestCall::Tick) {
            context.BroadcastDelegate(DelegatesOf(context, node).second);
        }
    });
    const ObjectHandle root = tree.Root("Root");
    const ObjectHandle a = tree.Child(root, "A");
    const ObjectHandle b = tree.Child(root, "B");
    const Guid task = tree.Add(a, "T", &source);
    // 켜진 상태 task가 없으면 Tick이 상태를 끝낸다.
    REQUIRE(tree.Add(root, "RT") != Guid{});
    REQUIRE(task != Guid{} && tree.Hear(tree.OnDelegate(root, b), task, "second"));
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.B") && run.Ticks("Root.B"));
    CHECK(run.Stops());
}

// 나가는 task가 알린 것을 남아 있는 부모의 전환이 같은 Tick에 듣는다.
TEST(StateTreeDelegate_TransitionOnExit) {
    DelegateScene tree;
    REQUIRE(tree.Ready());
    CallbackOf source([](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                         TestCall call) noexcept {
        if (call == TestCall::ExitState) {
            context.BroadcastDelegate(DelegatesOf(context, node).first);
        }
    });
    const ObjectHandle root = tree.Root("Root");
    const ObjectHandle a = tree.Child(root, "A");
    const ObjectHandle b = tree.Child(root, "B");
    const ObjectHandle c = tree.Child(root, "C");
    const Guid task = tree.Add(a, "T", &source);
    REQUIRE(tree.Add(root, "RT") != Guid{});
    REQUIRE(task != Guid{} && tree.Hear(tree.OnDelegate(root, c), task, "first"));
    REQUIRE(!tree.Goto(a, StateTreeTransitionTrigger::OnTick, b).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.C"));
    CHECK(run.Ticks("Root.C"));
    CHECK(run.Stops());
}

// 판정 중 task TriggerTransitions가 알린 것은 같은 Tick의 다음 판정이 본다. 판정마다 알려도 반복은
// 상한에서 멈춘다.
TEST(StateTreeDelegate_TransitionDuringTrigger) {
    for (const bool passes : {true, false}) {
        TransitionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle transition = tree.OnDelegate(tree.a, tree.b);
        REQUIRE(tree.Hear(transition, tree.task, "first"));
        REQUIRE(!tree.TransitionCondition(transition, "X", passes).IsNull());
        DelegateRun* running = nullptr;
        CallbackOf trigger([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                               TestCall call) noexcept {
            if (call == TestCall::TriggerTransitions) {
                context.BroadcastDelegate(InstanceOf<DelegateData>(*running, tree.task)->first);
            }
        });
        const ObjectHandle probe = tree.Task(tree.root, "P");
        REQUIRE(!probe.IsNull());
        tree.Get<ProbeTask>(probe)->shouldAffectTransitions = true;
        tree.Get<ProbeTask>(probe)->callback = &trigger;
        DelegateRun run(tree);
        REQUIRE(run.started);
        running = &run;
        CHECK(run.Ticks(passes ? "Root.B" : "Root.A"));
        // 첫 판정에서는 아직 듣지 못한다.
        CHECK(tree.log.Count("X", TestCall::TestCondition) == (passes ? 1 : MaxIterations - 1));
        CHECK(passes || tree.log.Count("P", TestCall::TriggerTransitions) == MaxIterations);
        CHECK(run.Stops());
    }
}

// 지연이 걸린 전환은 알림으로 기다리기 시작하고, 다 되면 알림 없이 전환한다.
TEST(StateTreeDelegate_TransitionDelay) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle transition = tree.OnDelegate(tree.a, tree.b);
    REQUIRE(tree.Hear(transition, tree.task, "first"));
    tree.Get<StateTreeTransition>(transition)->delayTransition = true;
    tree.Get<StateTreeTransition>(transition)->delayDuration = Step * 2;
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.A") && run.data.DelayedTransitions().IsEmpty());
    tree.broadcast = true;
    CHECK(run.Ticks("Root.A") && run.data.DelayedTransitions().Size() == 1);
    tree.broadcast = false;
    CHECK(run.Ticks("Root.A"));
    CHECK(run.Ticks("Root.B") && run.data.DelayedTransitions().IsEmpty());
    CHECK(run.Stops());
}

// EnterState에서 알린 것은 Start 뒤 첫 Tick의 판정이 보고, Tick 안의 들어가기면 같은 Tick의 다음
// 판정이 본다. 새 Start와 Stop은 남은 알림을 비운다.
TEST(StateTreeDelegate_TransitionFromEnter) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    bool broadcast = true;
    CallbackOf entering([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                            TestCall call) noexcept {
        if (broadcast && call == TestCall::EnterState) {
            context.BroadcastDelegate(DelegatesOf(context, node).first);
        }
    });
    const Guid inA = tree.Add(tree.a, "AT", &entering);
    const Guid inB = tree.Add(tree.b, "BT", &entering);
    REQUIRE(inA != Guid{} && inB != Guid{});
    REQUIRE(tree.Hear(tree.OnDelegate(tree.a, tree.b), inA, "first"));
    REQUIRE(tree.Hear(tree.OnDelegate(tree.b, tree.c), inB, "first"));
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.A"));
    CHECK(run.Ticks("Root.C"));
    for (const bool stop : {true, false}) {
        broadcast = true;
        REQUIRE(run.context.Start() == Status::Running);
        broadcast = false;
        CHECK(!stop || run.Stops());
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.Ticks("Root.A"));
    }

    CHECK(run.Stops());
}

// TryFollowTransitions의 OnDelegate 전환은 지금 판정하는 알림이 있을 때만 따라간다.
TEST(StateTreeDelegate_TransitionFollow) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    tree.Get<StateTreeState>(tree.b)->selectionBehavior =
        StateTreeStateSelectionBehavior::TryFollowTransitions;
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(tree.Hear(tree.OnDelegate(tree.b, tree.c), tree.task, "first"));
    // 알림이 목록에 들려면 활성 상태의 전환이 들어야 한다.
    const ObjectHandle hearing = tree.OnDelegate(tree.a, tree.a);
    REQUIRE(tree.Hear(hearing, tree.task, "first"));
    REQUIRE(!tree.TransitionCondition(hearing, "Never", false).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.A"));
    tree.broadcast = true;
    CHECK(run.Ticks("Root.C"));
    CHECK(run.Stops());
}

// 끝남의 종류다. Stopped는 Fails다. 표의 순서로 알린다.
TEST(StateTreeDelegate_CompletionKinds) {
    struct Case {
        Status result;
        StringView expected;
    };

    for (const Case& item : {Case{Status::Running, ""}, Case{Status::Succeeded, "sc"},
                             Case{Status::Failed, "fc"}, Case{Status::Stopped, "fc"}}) {
        DelegateScene tree;
        REQUIRE(tree.Ready());
        Trace trace;
        CallbackOf listening([&](StateTreeExecutionContext& context,
                                 const StateTreeRuntimeNode& node, TestCall call) noexcept {
            if (call != TestCall::EnterState) {
                return;
            }

            const DelegateData& data = DelegatesOf(context, node);
            const auto bind = [&](const StateTreeDelegateListener& listener, char mark) noexcept {
                CHECK(context.BindDelegate(
                    listener,
                    StateTreeDelegateCallback::CreateLambda(
                        [&trace, mark](StateTreeExecutionContext&) noexcept { trace.Add(mark); })));
            };
            bind(data.listener, 's');
            bind(data.other, 'f');
            bind(data.link.listener, 'c');
        });
        const ObjectHandle root = tree.Root("Root");
        const ObjectHandle probe = tree.Task(root, "P");
        REQUIRE(!probe.IsNull());
        tree.Get<ProbeTask>(probe)->tickResult = item.result;
        const Guid source = IdOf<ProbeTask>(tree, probe);
        const Guid listener = tree.Add(root, "L", &listening);
        const StateTreeBindingSegment inner[] = {tree.Field("link"), tree.LinkField("listener")};
        REQUIRE(listener != Guid{} &&
                tree.ListenCompletion(source, Completion::Succeeds, listener) &&
                tree.ListenCompletion(source, Completion::Fails, listener, "other") &&
                BindPath(tree, source, Segments(), listener, Segments(inner)) &&
                tree.SetCompletion(Completion::Completes));
        DelegateRun run(tree);
        REQUIRE(run.started);
        static_cast<void>(run.context.Tick(Step));
        CHECK(trace.Is(item.expected));
        static_cast<void>(run.context.Stop());
    }
}

// EnterState의 끝남을 전환이 듣는다. 완료 방식이 All이라 상태는 끝나지 않았다.
TEST(StateTreeDelegate_CompletionFromEnter) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle done = tree.Task(tree.a, "Done");
    REQUIRE(!done.IsNull() && !tree.Task(tree.a, "Busy").IsNull());
    tree.Get<ProbeTask>(done)->enterResult = Status::Succeeded;
    tree.Get<StateTreeState>(tree.a)->tasksCompletion = StateTreeTaskCompletionType::All;
    const Guid source = IdOf<ProbeTask>(tree, done);
    REQUIRE(tree.HearCompletion(tree.OnDelegate(tree.a, tree.c), source, Completion::Fails));
    REQUIRE(tree.HearCompletion(tree.OnDelegate(tree.a, tree.b), source, Completion::Succeeds));
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.A"));
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());
}

// FinishTask로 끝내면 바로 알리고, 이어서 같은 결과를 돌려줘도 다시 알리지 않는다. 전역 task도
// 같다. 다시 끝내도 칸이 그대로면 알리지 않는다.
TEST(StateTreeDelegate_CompletionFinishTask) {
    for (const bool global : {true, false}) {
        DelegateScene tree;
        REQUIRE(tree.Ready());
        Trace trace;
        CallbackOf listening([&](StateTreeExecutionContext& context,
                                 const StateTreeRuntimeNode& node, TestCall call) noexcept {
            if (call == TestCall::EnterState) {
                CHECK(context.BindDelegate(
                    DelegatesOf(context, node).listener,
                    StateTreeDelegateCallback::CreateLambda(
                        [&trace](StateTreeExecutionContext&) noexcept { trace.Add('s'); })));
            }
        });
        const ObjectHandle root = tree.Root("Root");
        const ObjectHandle state = global ? ObjectHandle{} : root;
        const ObjectHandle probe = tree.Task(state, "P");
        const Guid listener = tree.Add(state, "L", &listening);
        REQUIRE(!probe.IsNull() && listener != Guid{} && !tree.Task(root, "Busy").IsNull());
        ProbeTask* data = tree.Get<ProbeTask>(probe);
        data->finishIn = state_tree_fixture::ProbeStopPoint::Tick;
        data->finishTwice = true;
        data->tickResult = Status::Succeeded;
        tree.Get<StateTreeState>(root)->tasksCompletion = StateTreeTaskCompletionType::All;
        tree.Get<StateTree>(tree.tree)->globalTasksCompletion = StateTreeTaskCompletionType::All;
        REQUIRE(
            tree.ListenCompletion(IdOf<ProbeTask>(tree, probe), Completion::Succeeds, listener));
        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.Ticks("Root"));
        CHECK(trace.Is("s"));
        CHECK(run.Stops());
    }
}

// 끝남은 출력 복사 뒤에 알린다. 콜백이 끝난 task의 새 출력을 본다.
TEST(StateTreeDelegate_CompletionAfterOutput) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    DelegateRun* running = nullptr;
    int32 seen = 0;
    CallbackOf listening([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                             TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            CHECK(context.BindDelegate(
                DelegatesOf(context, node).listener,
                StateTreeDelegateCallback::CreateLambda([&](StateTreeExecutionContext&) noexcept {
                    seen = InstanceOf<DelegateData>(*running, tree.task)->count;
                })));
        }
    });
    const ObjectHandle probe = tree.Task(tree.a, "P");
    const Guid listener = tree.Add(tree.a, "L", &listening);
    REQUIRE(!probe.IsNull() && listener != Guid{});
    tree.Get<ProbeTask>(probe)->tickResult = Status::Succeeded;
    const Guid source = IdOf<ProbeTask>(tree, probe);
    const StateTreeBindingSegment result[] = {ProbeField(tree, "result")};
    const StateTreeBindingSegment count[] = {tree.Field("count")};
    REQUIRE(BindPath(tree, tree.task, Segments(count), source, Segments(result)));
    REQUIRE(tree.ListenCompletion(source, Completion::Succeeds, listener));
    REQUIRE(!tree.Goto(tree.a, Trigger::OnStateSucceeded, tree.b).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    running = &run;
    const int32 entered = InstanceOf<DelegateData>(run, tree.task)->count;
    CHECK(run.Ticks("Root.B"));
    CHECK(seen == entered + 1);
    CHECK(run.Stops());
}

} // namespace state_tree_delegate_transition_tests_file

} // namespace rocks::test
