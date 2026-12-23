#include "StateTreeLinkedTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeStartParameters.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>

// 여러 frame 실행 시험이다(Docs/Design/StateTree 10.9절, SR4c1): 지연 전환, event, delegate, 약한
// 문맥, 밖에서 넣은 요청, 태그로 Subtree에서 시작, 할당 실패.
namespace rocks::test {

namespace state_tree_linked_signal_tests_file {

namespace {

using namespace state_tree_linked_test;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

constexpr float Delay = 0.5f;

StateTreeStateHandle StateIn(const ExecRun& run, StringView name) noexcept {
    return state_tree_exec_test::StateNamed(*run.data.Template(), name);
}

// 들어간 task가 모두 나갔는지다.
bool Balanced(const TestCallLog& log) noexcept {
    return !log.Overflowed() &&
           log.CountCalls(TestCall::EnterState) == log.CountCalls(TestCall::ExitState);
}

} // namespace

// Subtree 안의 지연 전환은 그 frame이 사는 동안만 센다.
TEST(StateTreeLinked_Delay) {
    for (const bool leaves : {false, true}) {
        LinkedTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle delayed = tree.Goto(tree.x, Trigger::OnTick, tree.y);
        REQUIRE(!delayed.IsNull());
        tree.Get<StateTreeTransition>(delayed)->delayTransition = true;
        tree.Get<StateTreeTransition>(delayed)->delayDuration = Delay;
        DelegateRun run(tree);
        REQUIRE(run.started);
        REQUIRE(run.Ticks("Root.Call.Sub.X"));
        CHECK(run.data.DelayedTransitions().Size() == 1);
        if (leaves) {
            run.context.RequestTransition(StateIn(run, "B"));
            CHECK(run.Ticks("Root.B"));
            CHECK(run.data.DelayedTransitions().IsEmpty());
        } else {
            CHECK(run.Ticks("Root.Call.Sub.X"));
            CHECK(run.Ticks("Root.Call.Sub.Y"));
        }

        CHECK(run.Stops());
    }
}

// event는 어느 frame의 전환이나 쓸 수 있고, Subtree 안의 상태가 요구하는 event도 고를 때 본다.
TEST(StateTreeLinked_Event) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    REQUIRE(RequireEvent(tree, tree.x, EventDesc(tree.fight)));
    REQUIRE(!OnEvent(tree, tree.y, tree.x, EventDesc(tree.fight, Guid{}, false)).IsNull());
    REQUIRE(!OnEvent(tree, tree.root, tree.b, EventDesc(tree.other)).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.Y"));
    REQUIRE(run.context.SendEvent(TagOf(tree.fight)));
    CHECK(run.Ticks("Root.Call.Sub.X"));
    CHECK(!run.data.Events().HasEvents());
    REQUIRE(run.context.SendEvent(TagOf(tree.other)));
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());
}

// Subtree가 끝난 뒤의 다시 판정도 같은 event와 알림을 본다. 완료 전환보다 먼저다.
TEST(StateTreeLinked_SignalsSurviveCompletion) {
    for (const bool delegates : {false, true}) {
        LinkedTree tree;
        REQUIRE(tree.ready);
        CallbackOf broadcast([](StateTreeExecutionContext& context,
                                const StateTreeRuntimeNode& node, TestCall call) noexcept {
            if (call == TestCall::Tick) {
                context.BroadcastDelegate(DelegatesOf(context, node).first);
            }
        });
        const Guid source = tree.Add(tree.call, "Source", &broadcast);
        REQUIRE(source != Guid{});
        REQUIRE(!tree.Link(tree.x, Trigger::OnTick, Type::Succeeded).IsNull());
        REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.c).IsNull());
        if (delegates) {
            REQUIRE(tree.Hear(tree.OnDelegate(tree.call, tree.b), source, "first"));
        } else {
            REQUIRE(!OnEvent(tree, tree.call, tree.b, EventDesc(tree.fight)).IsNull());
        }

        DelegateRun run(tree);
        REQUIRE(run.started);
        REQUIRE(run.context.SendEvent(TagOf(tree.fight)));
        CHECK(run.Ticks("Root.B"));
        CHECK(!run.data.Events().HasEvents());
        CHECK(run.Stops());
    }
}

// Subtree 안에서 만든 약한 문맥의 요청은 그 상태가 소스다. frame이 사라지면 무효다.
TEST(StateTreeLinked_WeakContext) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    StateTreeWeakExecutionContext weak;
    CallbackOf capture([&weak](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                               TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            weak = context.MakeWeakExecutionContext();
        }
    });
    REQUIRE(tree.Add(tree.x, "Capture", &capture) != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(weak.IsValid());
    CHECK(weak.RequestTransition(StateIn(run, "Y")));
    // 소스가 Subtree 안이라 부르는 쪽은 유지된다.
    CHECK(run.Ticks("Root.Call.Sub.Y"));
    CHECK(!weak.IsValid());
    CHECK(run.Stops());
    weak = {};
}

// 콜백 밖의 요청은 뿌리가 소스다. Subtree 안의 상태를 고르면 더 깊은 frame을 찾지 않으므로 첫
// frame의 뿌리가 바뀐다.
TEST(StateTreeLinked_RequestFromOutside) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    DelegateRun run(tree);
    REQUIRE(run.started);
    run.context.RequestTransition(StateIn(run, "Y"));
    CHECK(run.Ticks("Sub.Y"));
    CHECK(FrameCount(run) == 1);
    CHECK(run.Stops());
}

// 태그로 Subtree에서 시작하면 그것이 첫 frame이고, 그 끝이 tree의 끝이다.
TEST(StateTreeLinked_StartInSubtree) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    tree.Get<StateTreeState>(tree.y)->tag.id = tree.fight;
    REQUIRE(!tree.Link(tree.y, Trigger::OnTick, Type::Succeeded).IsNull());
    ExecRun run(tree.Build(), tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready);
    StateTreeStartStateOverride start;
    start.tag.id = tree.fight;
    StateTreeStartParameters parameters;
    parameters.startState = start;
    REQUIRE(run.context.Start(parameters) == Status::Running);
    CHECK(run.ActiveIs("Sub.Y") && FrameCount(run) == 1);
    CHECK(CallsAre(tree.log, "GT.Enter+ ST.Enter+ YT.Enter+", EnterExit));
    CHECK(run.context.Tick(Step) == Status::Succeeded);
}

// 어느 할당이 실패해도 들어간 task는 모두 나가고 남는 자리와 블록이 없다.
TEST(StateTreeLinked_AllocationFailure) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    const auto runAll = [&](uint64 failFrom, bool once) noexcept {
        tree.log.Clear();
        // 앞 시도의 실패 설정이 남아 있으면 실행 상태도 만들지 못해 아무것도 보지 않는다.
        allocator.FailFrom(0);
        ExecRun run(templ, allocator, &tree.names.dictionary);
        CHECK(run.ready);
        if (once) {
            allocator.FailOnce(failFrom);
        } else {
            allocator.FailFrom(failFrom);
        }

        static_cast<void>(run.context.Start());
        static_cast<void>(run.context.Tick(Step));
        static_cast<void>(run.context.Tick(Step));
        const bool reached = run.ActiveIs("Root.Call.Sub.X");
        static_cast<void>(run.context.Stop());
        CHECK(run.data.ActiveSlotCount() == 0 && run.data.GlobalSlotCount() == 0);
        CHECK(Balanced(tree.log));
        return reached;
    };
    REQUIRE(runAll(0, false));
    const uint64 needed = allocator.attempts;
    REQUIRE(needed > 0 && allocator.live == 0);
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        CHECK(!runAll(attempt, false));
        CHECK(allocator.live == 0);
        static_cast<void>(runAll(attempt, true));
        CHECK(allocator.live == 0);
    }
}

} // namespace state_tree_linked_signal_tests_file

} // namespace rocks::test
