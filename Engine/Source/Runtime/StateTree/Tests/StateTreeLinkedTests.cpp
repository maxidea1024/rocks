#include "StateTreeLinkedTestSupport.h"

#include <Base/InitializerList.h>

// 여러 frame 실행 시험이다(Docs/Design/StateTree 10.9절, SR4c1): 들어가기·나가기·Tick 순서, 연결
// 상태의 유지와 새로 들어가기, frame을 넘는 전환과 fallback, 재귀와 상한, 완료 전파.
namespace rocks::test {

namespace state_tree_linked_tests_file {

namespace {

using namespace state_tree_linked_test;
using Behavior = StateTreeStateSelectionBehavior;
using Priority = StateTreeTransitionPriority;
using Rule = StateTreeTransitionChangeTypeRules;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

constexpr const char* RecursionError =
    "State Tree ({Asset}) state '{State}' can't recursively enter subtree '{Target}'";
constexpr const char* TooManySubtreesError =
    "State Tree ({Asset}) state '{State}' can't enter subtree '{Target}': more than {Limit} "
    "subtrees would be active";
constexpr const char* TooDeepError =
    "State Tree ({Asset}) reached the maximum depth selecting '{State}'";

// 시작해 기록을 비우고 한 번 Tick한 뒤에도 돌고 활성 경로가 path이며, 그 Tick의 들어가기·나가기가
// calls인지다.
bool TickGives(EventScene& tree, StringView path, StringView calls) noexcept {
    DelegateRun run(tree);
    if (!run.started) {
        return false;
    }

    tree.log.Clear();
    const bool reached = run.Ticks(path);
    const bool called = CallsAre(tree.log, calls, EnterExit);
    return reached && called && run.Stops();
}

} // namespace

// 들어가기와 Tick은 경로 순, 나가기는 그 역순이다. frame은 연결 상태 바로 뒤에서 시작한다.
TEST(StateTreeLinked_Order) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.ActiveIs("Root.Call.Sub.X"));
    CHECK(CallsAre(tree.log, "GT.Enter+ RT.Enter+ CT.Enter+ ST.Enter+ XT.Enter+", EnterExit));
    const Span<const StateTreeActiveFrame> frames = run.context.ActiveStates().Frames();
    REQUIRE(frames.Size() == 2);
    CHECK(frames[0].statesBegin == 0 && frames[1].statesBegin == 2);
    CHECK(run.data.Template()->StateName(frames[1].rootState) == "Sub");
    // Root·Call·Sub·X의 task 자리 넷이 이어진다.
    const usize slots = run.data.ActiveSlotCount();

    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Sub.X"));
    CHECK(CallsAre(tree.log, "GT.Tick RT.Tick CT.Tick ST.Tick XT.Tick", Calls(TestCall::Tick)));
    CHECK(run.data.ActiveSlotCount() == slots);

    tree.log.Clear();
    CHECK(run.Stops());
    CHECK(CallsAre(tree.log, "XT.Exit+ ST.Exit+ CT.Exit+ RT.Exit+ GT.Exit+", EnterExit));
    CHECK(run.data.ActiveSlotCount() == 0);
}

// Subtree 안의 전환은 부르는 쪽을 건드리지 않는다.
TEST(StateTreeLinked_TransitionInside) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.y).IsNull());
    CHECK(TickGives(tree, "Root.Call.Sub.Y", "XT.Exit+ YT.Enter+"));
}

// Subtree 안에서 부모 frame의 상태로 바로 나갈 수 있다. 부모 frame의 전환도 Subtree를 함께
// 내보낸다. 다시 들어가면 모두 새로 들어간다.
TEST(StateTreeLinked_TransitionToParentFrame) {
    for (const bool fromInside : {true, false}) {
        LinkedTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!tree.Goto(fromInside ? tree.x : tree.call, Trigger::OnTick, tree.b).IsNull());
        REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
        DelegateRun run(tree);
        REQUIRE(run.started);
        const usize slots = run.data.ActiveSlotCount();
        const uint32 firstId = run.context.ActiveStates().Last().id;
        tree.log.Clear();
        CHECK(run.Ticks("Root.B"));
        CHECK(CallsAre(tree.log, "XT.Exit+ ST.Exit+ CT.Exit+ BT.Enter+", EnterExit));
        CHECK(FrameCount(run) == 1);
        tree.log.Clear();
        CHECK(run.Ticks("Root.Call.Sub.X"));
        CHECK(CallsAre(tree.log, "BT.Exit+ CT.Enter+ ST.Enter+ XT.Enter+", EnterExit));
        CHECK(FrameCount(run) == 2 && run.data.ActiveSlotCount() == slots);
        CHECK(run.context.ActiveStates().Last().id != firstId);
        CHECK(run.Stops());
    }
}

// 연결 상태를 다시 고르면 활성인 Subtree 상태가 유지된다. ForceChanged면 모두 새로 들어간다.
TEST(StateTreeLinked_Reselect) {
    for (const bool changed : {false, true}) {
        LinkedTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle again = tree.Goto(tree.root, Trigger::OnTick, tree.call);
        REQUIRE(!again.IsNull());
        if (changed) {
            tree.Get<StateTreeTransition>(again)->reactivateTargetState = Rule::ForceChanged;
        }

        CHECK(TickGives(tree, "Root.Call.Sub.X",
                        changed ? "XT.Exit+ ST.Exit+ CT.Exit+ CT.Enter+ ST.Enter+ XT.Enter+"
                                : "XT.Exit= ST.Exit= CT.Exit= CT.Enter= ST.Enter= XT.Enter="));
    }
}

// 유지되는 Subtree 안에서도 고르기는 처음부터다: Y가 활성이어도 첫 자식 X로 간다.
TEST(StateTreeLinked_ReselectOtherChild) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.y).IsNull());
    const ObjectHandle again = tree.Goto(tree.y, Trigger::OnTick, tree.call);
    REQUIRE(!again.IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started && run.Ticks("Root.Call.Sub.Y"));
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Sub.X"));
    CHECK(
        CallsAre(tree.log, "YT.Exit+ ST.Exit= CT.Exit= CT.Enter= ST.Enter= XT.Enter+", EnterExit));
    CHECK(run.Stops());
}

// 같은 Subtree를 두 상태가 번갈아 부른다. 부르는 쪽이 바뀌면 Subtree도 새로 들어간다. 오래
// 되풀이해도 자리가 늘지 않는다.
TEST(StateTreeLinked_TwoCallers) {
    constexpr uint32 Rounds = 40;
    LinkedTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle other = tree.Linked(tree.root, "Other", tree.sub);
    REQUIRE(!tree.Task(other, "OT").IsNull());
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, other).IsNull());
    REQUIRE(!tree.Goto(other, Trigger::OnTick, tree.call, Priority::High).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    const usize slots = run.data.ActiveSlotCount();
    for (uint32 round = 0; round < Rounds; ++round) {
        tree.log.Clear();
        REQUIRE(run.Ticks("Root.Other.Sub.X"));
        CHECK(CallsAre(tree.log, "XT.Exit+ ST.Exit+ CT.Exit+ OT.Enter+ ST.Enter+ XT.Enter+",
                       EnterExit));
        REQUIRE(run.Ticks("Root.Call.Sub.X"));
        CHECK(run.data.ActiveSlotCount() == slots);
    }

    CHECK(run.Stops());
}

// Subtree가 다시 Subtree를 부른다. 가운데 frame의 전환은 그 아래만 내보낸다.
TEST(StateTreeLinked_ThreeFrames) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle deep = tree.Subtree(ObjectHandle{}, "Deep");
    REQUIRE(!tree.Task(deep, "DT").IsNull());
    const ObjectHandle inner = tree.Linked(tree.sub, "Inner", deep);
    REQUIRE(!tree.Task(inner, "IT").IsNull());
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, inner).IsNull());
    REQUIRE(!tree.Goto(inner, Trigger::OnTick, tree.y).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    CHECK(run.Ticks("Root.Call.Sub.Inner.Deep"));
    CHECK(FrameCount(run) == 3);
    CHECK(run.Ticks("Root.Call.Sub.Y"));
    CHECK(FrameCount(run) == 2);
    CHECK(
        CallsAre(tree.log, "XT.Exit+ IT.Enter+ DT.Enter+ DT.Exit+ IT.Exit+ YT.Enter+", EnterExit));
    CHECK(run.Stops());
}

// 이미 든 Subtree를 다시 부르는 상태는 실패하고 부모가 다음 자식을 고른다.
TEST(StateTreeLinked_Recursion) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle first = exec.Subtree(ObjectHandle{}, "S1");
    const ObjectHandle second = exec.Subtree(ObjectHandle{}, "S2");
    REQUIRE(!exec.Linked(root, "L0", first).IsNull());
    REQUIRE(!exec.Linked(first, "L1", second).IsNull());
    REQUIRE(!exec.Linked(second, "L2", first).IsNull());
    REQUIRE(!exec.Child(second, "Z").IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.L0.S1.L1.S2.Z"));
    CHECK(logs.Count(LogLevel::Error, RecursionError) == 1);
    CHECK(run.context.Stop() == Status::Stopped);
}

// frame은 StateTreeMaxActiveFrames개까지다. 넘으면 Error 뒤 부르는 쪽 뿌리의 다음 자식을 고른다.
TEST(StateTreeLinked_FrameLimit) {
    for (const uint32 subtrees : {StateTreeMaxActiveFrames - 1, StateTreeMaxActiveFrames}) {
        const bool fits = subtrees < StateTreeMaxActiveFrames;
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        ObjectHandle caller = exec.Root("Root");
        const ObjectHandle root = caller;
        for (uint32 index = 0; index < subtrees; ++index) {
            const ObjectHandle subtree = exec.Subtree(ObjectHandle{}, "S");
            REQUIRE(!exec.Linked(caller, "L", subtree).IsNull());
            caller = subtree;
        }

        REQUIRE(!exec.Child(root, "B").IsNull());
        ExecRun run(exec.Build(), exec.scene.env.allocator);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        CHECK(run.ActiveIs("Root.B") == !fits);
        CHECK(FrameCount(run) == (fits ? StateTreeMaxActiveFrames : 1u));
        CHECK(logs.Count(LogLevel::Error, TooManySubtreesError) == (fits ? 0u : 1u));
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 이은 경로는 StateTreeMaxActivePathStates개까지다.
TEST(StateTreeLinked_PathLimit) {
    // Root와 부르는 상태 둘 뒤에 다섯 상태씩 여섯 frame이면 꼭 찬다.
    constexpr uint32 Subtrees = 6;
    constexpr uint32 StatesInSubtree = 5;
    static_assert(2 + Subtrees * StatesInSubtree == StateTreeMaxActivePathStates,
                  "the path is exactly full");
    for (const uint32 extra : {0u, 1u}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("R");
        ObjectHandle caller = root;
        for (uint32 index = 0; index < Subtrees; ++index) {
            const ObjectHandle subtree = exec.Subtree(ObjectHandle{}, "S");
            REQUIRE(!exec.Linked(caller, "L", subtree).IsNull());
            const bool last = index + 1 == Subtrees;
            // 마지막이 아니면 한 자리는 다음을 부르는 상태가 쓴다.
            const uint32 depth = last ? StatesInSubtree + extra : StatesInSubtree - 1;
            caller = subtree;
            for (uint32 child = 1; child < depth; ++child) {
                caller = exec.Child(caller, "D");
            }
        }

        REQUIRE(!exec.Child(root, "B").IsNull());
        ExecRun run(exec.Build(), exec.scene.env.allocator);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        CHECK(run.context.ActiveStates().Num() == (extra == 0 ? StateTreeMaxActivePathStates : 2u));
        CHECK(run.ActiveIs("R.B") == (extra != 0));
        CHECK(logs.Count(LogLevel::Error, TooDeepError) == extra);
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 다음 형제 fallback은 자기 frame에서도, 더 얕은 frame의 대상에도 쓴다(SRD83).
TEST(StateTreeLinked_Fallback) {
    for (const bool toParentFrame : {false, true}) {
        LinkedTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle rejected = toParentFrame ? tree.b : tree.y;
        REQUIRE(!tree.EnterCondition(rejected, "No", false).IsNull());
        REQUIRE(!tree.Task(tree.Child(tree.sub, "Z"), "ZT").IsNull());
        StateTreeStateHandle target;
        ProbeTask* task = tree.Get<ProbeTask>(tree.xt);
        task->shouldAffectTransitions = true;
        task->requestIn = state_tree_fixture::ProbeStopPoint::TriggerTransitions;
        task->requestTarget = &target;
        task->requestFallback = StateTreeSelectionFallback::NextSelectableSibling;
        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        REQUIRE(templ.Get() != nullptr);
        target = templ->FindState(tree.Get<StateTreeState>(rejected)->id);
        ExecRun run(templ, tree.scene.env.allocator, &tree.names.dictionary);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        REQUIRE(run.context.Tick(Step) == Status::Running);
        CHECK(run.ActiveIs(toParentFrame ? "Root.C" : "Root.Call.Sub.Z"));
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// Subtree를 바로 고르면: 소스의 frame부터 위에 그 뿌리가 있으면 그 frame을 쓰고, 없으면(더 깊은
// frame은 보지 않는다) 첫 frame의 뿌리가 바뀐다. 전역 task는 그대로다.
TEST(StateTreeLinked_TransitionToSubtree) {
    for (const bool fromInside : {true, false}) {
        LinkedTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!tree.Goto(fromInside ? tree.x : tree.call, Trigger::OnTick, tree.sub).IsNull());
        CHECK(TickGives(tree, fromInside ? "Root.Call.Sub.X" : "Sub.X",
                        fromInside ? "XT.Exit= ST.Exit= ST.Enter= XT.Enter="
                                   : "XT.Exit+ ST.Exit+ CT.Exit+ RT.Exit+ ST.Enter+ XT.Enter+"));
    }
}

// TryFollowTransitions가 부르는 쪽의 상태로 나갈 수 있다. 고르던 frame은 버려진다.
TEST(StateTreeLinked_FollowOut) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    tree.Get<StateTreeState>(tree.x)->selectionBehavior = Behavior::TryFollowTransitions;
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.b).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.ActiveIs("Root.B") && FrameCount(run) == 1);
    CHECK(CallsAre(tree.log, "GT.Enter+ RT.Enter+ BT.Enter+", EnterExit));
    CHECK(run.Stops());
}

// 새로 여는 frame의 condition은 앞 frame의 같은 Subtree 값을 읽지 않는다. 유지되는 Subtree
// 안에서는 읽는다.
TEST(StateTreeLinked_NewFrameReadsNoOldData) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle other = tree.Linked(tree.root, "Other", tree.sub);
    REQUIRE(!other.IsNull());
    // X는 ST의 값을 읽을 수 있을 때만 들어간다.
    const ObjectHandle condition = tree.EnterCondition(tree.x, "Reads", true);
    REQUIRE(!condition.IsNull());
    const StateTreeBindingSegment value[] = {ProbeField(tree, "value")};
    REQUIRE(BindPath(tree, IdOf<ProbeTask>(tree, tree.st), Segments(value),
                     IdOf<ProbeCondition>(tree, condition), Segments(value)));
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, other).IsNull());
    REQUIRE(!tree.Goto(tree.y, Trigger::OnTick, tree.x, Priority::Low).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.ActiveIs("Root.Call.Sub.Y"));
    CHECK(run.Ticks("Root.Other.Sub.Y"));
    CHECK(run.Ticks("Root.Other.Sub.X"));
    CHECK(run.Stops());
}

// Subtree가 끝나면 부른 상태가 같은 결과로 끝나고, 그 상태의 완료 전환이 같은 Tick에 돈다.
TEST(StateTreeLinked_Completion) {
    struct Case {
        Status result;
        Type link;
        StringView path;
    };

    for (const Case& item : {Case{Status::Succeeded, Type::Succeeded, "Root.B"},
                             Case{Status::Failed, Type::Failed, "Root.C"},
                             // X의 결과가 아니라 전환의 대상이 부른 상태의 결과다.
                             Case{Status::Succeeded, Type::Failed, "Root.C"}}) {
        LinkedTree tree;
        REQUIRE(tree.ready);
        tree.Finish(tree.xt, item.result);
        REQUIRE(!tree.Link(tree.x, Trigger::OnStateCompleted, item.link).IsNull());
        REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.b).IsNull());
        REQUIRE(!tree.Goto(tree.call, Trigger::OnStateFailed, tree.c).IsNull());
        const bool toB = item.path == "Root.B";
        CHECK(TickGives(tree, item.path,
                        toB ? "XT.Exit+ ST.Exit+ CT.Exit+ BT.Enter+"
                            : "XT.Exit+ ST.Exit+ CT.Exit+ CCT.Enter+"));
    }
}

// Subtree 안에 완료 전환이 없으면 부모 frame까지 올라가 찾는다.
TEST(StateTreeLinked_CompletionClimbsFrames) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    tree.Finish(tree.xt, Status::Succeeded);
    REQUIRE(!tree.Goto(tree.root, Trigger::OnStateSucceeded, tree.b).IsNull());
    CHECK(TickGives(tree, "Root.B", "XT.Exit+ ST.Exit+ CT.Exit+ BT.Enter+"));
}

// 가장 깊은 Subtree의 끝이 한 Tick에 frame마다 올라간다. 첫 frame의 끝은 tree를 끝낸다.
TEST(StateTreeLinked_CompletionNested) {
    for (const bool endsTree : {false, true}) {
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle first = exec.Subtree(ObjectHandle{}, "S1");
        const ObjectHandle second = exec.Subtree(ObjectHandle{}, "S2");
        const ObjectHandle outer = exec.Linked(root, "L0", first);
        const ObjectHandle inner = exec.Linked(first, "L1", second);
        const ObjectHandle b = exec.Child(root, "B");
        const ObjectHandle task = exec.Task(second, "T");
        REQUIRE(!outer.IsNull() && !inner.IsNull() && !b.IsNull() && !task.IsNull());
        exec.Get<ProbeTask>(task)->tickResult = Status::Succeeded;
        REQUIRE(!exec.Link(second, Trigger::OnStateSucceeded, Type::Succeeded).IsNull());
        REQUIRE(!exec.Link(inner, Trigger::OnStateSucceeded, Type::Failed).IsNull());
        const ObjectHandle last = endsTree
                                      ? exec.Link(outer, Trigger::OnStateFailed, Type::Succeeded)
                                      : exec.Goto(outer, Trigger::OnStateFailed, b);
        REQUIRE(!last.IsNull());
        ExecRun run(exec.Build(), exec.scene.env.allocator);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        REQUIRE(run.ActiveIs("Root.L0.S1.L1.S2"));
        CHECK(run.context.Tick(Step) == (endsTree ? Status::Succeeded : Status::Running));
        CHECK(run.ActiveIs(endsTree ? "" : "Root.B"));
        CHECK(exec.log.Count("T", TestCall::ExitState) == 1);
        static_cast<void>(run.context.Stop());
    }
}

// 끝난 연결 상태에 완료 전환이 없으면 뿌리부터 다시 고른다.
TEST(StateTreeLinked_CompletionWithoutTransition) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    tree.Finish(tree.xt, Status::Succeeded);
    REQUIRE(!tree.Link(tree.x, Trigger::OnStateSucceeded, Type::Succeeded).IsNull());
    CHECK(TickGives(tree, "Root.Call.Sub.X",
                    "XT.Exit+ ST.Exit+ CT.Exit+ RT.Exit= RT.Enter= CT.Enter+ ST.Enter+ "
                    "XT.Enter+"));
}

// 켜진 task가 하나도 없으면 이은 경로의 마지막 상태가 끝난다.
TEST(StateTreeLinked_NoTasks) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle subtree = exec.Subtree(ObjectHandle{}, "Sub");
    const ObjectHandle call = exec.Linked(root, "Call", subtree);
    const ObjectHandle x = exec.Child(subtree, "X");
    const ObjectHandle b = exec.Child(root, "B");
    REQUIRE(!exec.Link(x, Trigger::OnStateSucceeded, Type::Succeeded).IsNull());
    REQUIRE(!exec.Goto(call, Trigger::OnStateSucceeded, b).IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    CHECK(run.context.Tick(Step) == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 연결 상태의 task가 실패하면 Subtree의 task는 그 Tick에 돌지 않는다.
TEST(StateTreeLinked_CallerTaskFails) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    tree.Finish(tree.ct, Status::Failed);
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateFailed, tree.c).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    CHECK(run.Ticks("Root.C"));
    CHECK(CallsAre(tree.log, "GT.Tick RT.Tick CT.Tick", Calls(TestCall::Tick)));
    CHECK(CallsAre(tree.log, "XT.Completed ST.Completed CT.Completed RT.Completed",
                   Calls(TestCall::StateCompleted)));
    CHECK(run.Stops());
}

// 같은 우선순위면 더 깊은 상태의 전환이, 아니면 높은 쪽이 이긴다.
TEST(StateTreeLinked_TransitionPriority) {
    for (const Priority priority : {Priority::Normal, Priority::High}) {
        LinkedTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, tree.y).IsNull());
        REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.b, priority).IsNull());
        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.Ticks(priority == Priority::Normal ? "Root.Call.Sub.Y" : "Root.B"));
        CHECK(run.Stops());
    }
}

// Subtree가 끝나면 부모 frame까지만 놓고 다시 판정한다. 그 frame의 보통 전환이 완료 전환보다
// 먼저고, 전환 task는 한 번 더 불린다.
TEST(StateTreeLinked_CompletionEvaluatesAgain) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    for (const ObjectHandle task : {tree.gt, tree.rt, tree.ct, tree.st, tree.xt}) {
        tree.Get<ProbeTask>(task)->shouldAffectTransitions = true;
    }

    REQUIRE(!tree.Link(tree.x, Trigger::OnTick, Type::Succeeded).IsNull());
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.b).IsNull());
    REQUIRE(!tree.Goto(tree.root, Trigger::OnTick, tree.c).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    tree.log.Clear();
    CHECK(run.Ticks("Root.C"));
    CHECK(CallsAre(tree.log,
                   "XT.Trigger ST.Trigger CT.Trigger RT.Trigger GT.Trigger CT.Trigger RT.Trigger "
                   "GT.Trigger",
                   Calls(TestCall::TriggerTransitions)));
    CHECK(run.Stops());
}

} // namespace state_tree_linked_tests_file

} // namespace rocks::test
