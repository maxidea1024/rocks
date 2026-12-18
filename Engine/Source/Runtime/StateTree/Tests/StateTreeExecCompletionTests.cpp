#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <StateTree/Execution/StateTreeTasksCompletionStatus.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 4.14절, SR1b): task 완료 칸 — Any·All, 실패 우선,
// 완료 제외 task, 꺼진 task, 빈 상태, 버퍼 경계, 전역 task 완료, 다시 들어갈 때 칸 초기화,
// ResetStatus의 자기 bit(SRD31 — 단위와 실행 길), Sustained 재진입의 reselect 거짓 task
// (UE TasksCompletion_*).
namespace rocks::test {

namespace state_tree_exec_completion_tests_file {

namespace {

using state_tree_exec_test::Calls;
using state_tree_exec_test::CallsAre;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

// 노드 이름 버퍼 크기다.
constexpr usize TaskNameBytes = 16;

// Root[A, Done, Fail] 트리다. A는 성공하면 Done, 실패하면 Fail로 간다. Done·Fail은 Running task를
// 하나씩 둔다(DT·FT).
struct CompletionTree {
    explicit CompletionTree(uint64 id) noexcept : exec(id) {
        root = exec.Root("Root");
        a = exec.Child(root, "A");
        done = exec.Child(root, "Done");
        fail = exec.Child(root, "Fail");
        doneTask = exec.Task(done, "DT");
        failTask = exec.Task(fail, "FT");
        toDone = exec.Goto(a, Trigger::OnStateSucceeded, done);
        toFail = exec.Goto(a, Trigger::OnStateFailed, fail);
    }

    bool Ready() const noexcept {
        return exec.scene.registered && !fail.IsNull() && !doneTask.IsNull() &&
               !failTask.IsNull() && !toDone.IsNull() && !toFail.IsNull();
    }

    // A에 task를 더한다(tickResult·ticksBeforeResult).
    ObjectHandle Task(StringView name, Status tickResult, int32 ticksBeforeResult = 0) noexcept {
        const ObjectHandle task = exec.Task(a, name);
        if (ProbeTask* data = exec.Get<ProbeTask>(task)) {
            data->tickResult = tickResult;
            data->ticksBeforeResult = ticksBeforeResult;
        }

        return task;
    }

    ProbeTask* Probe(ObjectHandle task) noexcept {
        return exec.Get<ProbeTask>(task);
    }

    void Completion(StateTreeTaskCompletionType type) noexcept {
        exec.Get<StateTreeState>(a)->tasksCompletion = type;
    }

    ExecScene exec;
    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle done;
    ObjectHandle fail;
    ObjectHandle doneTask;
    ObjectHandle failTask;
    ObjectHandle toDone;
    ObjectHandle toFail;
};

// tree를 빌드해 시작한 뒤 ticks번 Tick하고 활성 경로가 path인지 본다.
bool RunsTo(CompletionTree& tree, uint32 ticks, StringView path) noexcept {
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    if (templ.Get() == nullptr) {
        return false;
    }

    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    bool matched = false;
    {
        ExecRun run(templ, allocator);
        if (!run.ready || run.context.Start() != Status::Running) {
            return false;
        }

        for (uint32 tick = 0; tick < ticks; ++tick) {
            static_cast<void>(run.context.Tick(0.1f));
        }

        matched = run.ActiveIs(path);
        static_cast<void>(run.context.Stop());
    }

    return matched && allocator.live == 0;
}

} // namespace

TEST(StateTreeExec_Completion_AnyAll) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // Any: 하나가 성공하면 상태가 성공한다.
    {
        CompletionTree tree(200);
        REQUIRE(tree.Ready());
        REQUIRE(!tree.Task("T1", Status::Succeeded).IsNull());
        REQUIRE(!tree.Task("T2", Status::Running).IsNull());
        CHECK(RunsTo(tree, 1, "Root.Done"));
        CHECK(tree.exec.log.Find("T2", TestCall::ExitState).status == Status::Succeeded);
    }

    // All: 모두 끝나야 성공한다. 끝난 task는 다시 tick하지 않는다.
    for (const uint32 ticks : {1u, 2u, 3u}) {
        CompletionTree tree(200 + ticks);
        REQUIRE(tree.Ready());
        tree.Completion(StateTreeTaskCompletionType::All);
        REQUIRE(!tree.Task("T1", Status::Succeeded).IsNull());
        REQUIRE(!tree.Task("T2", Status::Succeeded, 2).IsNull());
        CHECK(RunsTo(tree, ticks, ticks < 3 ? "Root.A" : "Root.Done"));
        CHECK(tree.exec.log.Count("T1", TestCall::Tick) == 1);
        CHECK(tree.exec.log.Count("T2", TestCall::Tick) == ticks);
    }

    // All: 성공과 Stopped가 섞여 다 끝나면 성공이다.
    {
        CompletionTree tree(204);
        REQUIRE(tree.Ready());
        tree.Completion(StateTreeTaskCompletionType::All);
        REQUIRE(!tree.Task("T1", Status::Succeeded).IsNull());
        REQUIRE(!tree.Task("T2", Status::Stopped).IsNull());
        CHECK(RunsTo(tree, 1, "Root.Done"));
    }

    // All: 모두 Stopped면 Stopped다 — 성공·실패 전환이 받지 않아 뿌리로 되돌아간다.
    {
        CompletionTree tree(205);
        REQUIRE(tree.Ready());
        tree.Completion(StateTreeTaskCompletionType::All);
        REQUIRE(!tree.Task("T1", Status::Stopped).IsNull());
        CHECK(RunsTo(tree, 1, "Root.A"));
        CHECK(tree.exec.log.Count("T1", TestCall::EnterState) == 2);
        CHECK(tree.exec.log.Find("T1", TestCall::StateCompleted).status == Status::Stopped);
    }
}

TEST(StateTreeExec_Completion_FailurePriority) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    for (const StateTreeTaskCompletionType type :
         {StateTreeTaskCompletionType::Any, StateTreeTaskCompletionType::All}) {
        // 같은 Tick의 성공과 실패는 실패가 이긴다(Any_FailPriorityOverSucceeded).
        CompletionTree first(type == StateTreeTaskCompletionType::Any ? 210 : 211);
        REQUIRE(first.Ready());
        first.Completion(type);
        REQUIRE(!first.Task("T1", Status::Succeeded).IsNull());
        REQUIRE(!first.Task("T2", Status::Failed).IsNull());
        CHECK(RunsTo(first, 1, "Root.Fail"));

        // 실패한 task 뒤의 task는 그 Tick에 tick하지 않는다.
        CompletionTree second(type == StateTreeTaskCompletionType::Any ? 212 : 213);
        REQUIRE(second.Ready());
        second.Completion(type);
        REQUIRE(!second.Task("T1", Status::Failed).IsNull());
        REQUIRE(!second.Task("T2", Status::Running).IsNull());
        CHECK(RunsTo(second, 1, "Root.Fail"));
        CHECK(second.exec.log.Count("T2", TestCall::Tick) == 0);
    }
}

TEST(StateTreeExec_Completion_NonConsideredTasks) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // 완료에 들지 않는 task의 성공은 상태를 끝내지 않는다.
    {
        CompletionTree tree(220);
        REQUIRE(tree.Ready());
        const ObjectHandle t1 = tree.Task("T1", Status::Succeeded);
        REQUIRE(!t1.IsNull());
        tree.Probe(t1)->consideredForCompletion = false;
        REQUIRE(!tree.Task("T2", Status::Running).IsNull());
        CHECK(RunsTo(tree, 3, "Root.A"));
        CHECK(tree.exec.log.Count("T1", TestCall::Tick) == 1);
        CHECK(tree.exec.log.Count("T2", TestCall::Tick) == 3);
    }

    // 완료에 드는 task가 없는 상태는 task가 끝나도 끝나지 않는다.
    for (const StateTreeTaskCompletionType type :
         {StateTreeTaskCompletionType::Any, StateTreeTaskCompletionType::All}) {
        CompletionTree tree(type == StateTreeTaskCompletionType::Any ? 221 : 222);
        REQUIRE(tree.Ready());
        tree.Completion(type);
        const ObjectHandle t1 = tree.Task("T1", Status::Succeeded);
        REQUIRE(!t1.IsNull());
        tree.Probe(t1)->consideredForCompletion = false;
        CHECK(RunsTo(tree, 3, "Root.A"));
    }

    // 완료에 들지 않는 task의 EnterState 실패는 상태를 실패시키지 않고 다음 task도 들어간다
    // (IneligibleTaskEnterStateFail).
    {
        CompletionTree tree(223);
        REQUIRE(tree.Ready());
        const ObjectHandle t1 = tree.Task("T1", Status::Running);
        REQUIRE(!t1.IsNull());
        tree.Probe(t1)->consideredForCompletion = false;
        tree.Probe(t1)->enterResult = Status::Failed;
        REQUIRE(!tree.Task("T2", Status::Running).IsNull());
        CHECK(RunsTo(tree, 2, "Root.A"));
        CHECK(tree.exec.log.Count("T2", TestCall::EnterState) == 1);
        CHECK(tree.exec.log.Count("T1", TestCall::Tick) == 0);
        CHECK(tree.exec.log.Count("T2", TestCall::Tick) == 2);
    }

    // 완료에 드는 task의 EnterState 실패는 남은 task를 들어가지 않고, 나갈 때도 부르지 않는다.
    {
        CompletionTree tree(224);
        REQUIRE(tree.Ready());
        const ObjectHandle t1 = tree.Task("T1", Status::Running);
        REQUIRE(!t1.IsNull());
        tree.Probe(t1)->enterResult = Status::Failed;
        REQUIRE(!tree.Task("T2", Status::Running).IsNull());
        CHECK(RunsTo(tree, 1, "Root.Fail"));
        CHECK(tree.exec.log.Count("T1", TestCall::ExitState) == 1);
        CHECK(tree.exec.log.Count("T2", TestCall::EnterState) == 0);
        CHECK(tree.exec.log.Count("T2", TestCall::ExitState) == 0);
        CHECK(tree.exec.log.Count("T2", TestCall::StateCompleted) == 0);
    }
}

TEST(StateTreeExec_Completion_DisabledAndEmpty) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // 가운데 꺼진 task는 들어가지도 tick하지도 않고 완료에 들지 않는다(DisabledTaskInMiddle).
    for (const StateTreeTaskCompletionType type :
         {StateTreeTaskCompletionType::Any, StateTreeTaskCompletionType::All}) {
        CompletionTree tree(type == StateTreeTaskCompletionType::Any ? 230 : 231);
        REQUIRE(tree.Ready());
        tree.Completion(type);
        REQUIRE(!tree.Task("T1", Status::Succeeded, 1).IsNull());
        const ObjectHandle t2 = tree.Task("T2", Status::Succeeded);
        REQUIRE(!t2.IsNull());
        tree.Probe(t2)->taskEnabled = false;
        REQUIRE(!tree.Task("T3", Status::Succeeded, 1).IsNull());
        CHECK(RunsTo(tree, 1, "Root.A"));
        CHECK(tree.exec.log.Count("T2", TestCall::EnterState) == 0);
        CHECK(tree.exec.log.Count("T2", TestCall::Tick) == 0);
        CHECK(tree.exec.log.Count("T2", TestCall::ExitState) == 0);
        CHECK(tree.exec.log.Count("T3", TestCall::Tick) == 1);
    }

    for (const StateTreeTaskCompletionType type :
         {StateTreeTaskCompletionType::Any, StateTreeTaskCompletionType::All}) {
        CompletionTree tree(type == StateTreeTaskCompletionType::Any ? 232 : 233);
        REQUIRE(tree.Ready());
        tree.Completion(type);
        REQUIRE(!tree.Task("T1", Status::Succeeded, 1).IsNull());
        const ObjectHandle t2 = tree.Task("T2", Status::Running);
        REQUIRE(!t2.IsNull());
        tree.Probe(t2)->taskEnabled = false;
        REQUIRE(!tree.Task("T3", Status::Succeeded, 1).IsNull());
        CHECK(RunsTo(tree, 2, "Root.Done"));
    }

    // task가 없는 상태: 켜진 task가 하나도 없으면 마지막 상태가 성공한다.
    {
        CompletionTree tree(234);
        REQUIRE(tree.Ready());
        CHECK(RunsTo(tree, 1, "Root.Done"));
    }

    // 켜진 task가 없어도(모두 꺼짐) 같다.
    {
        CompletionTree tree(235);
        REQUIRE(tree.Ready());
        const ObjectHandle t1 = tree.Task("T1", Status::Running);
        REQUIRE(!t1.IsNull());
        tree.Probe(t1)->taskEnabled = false;
        CHECK(RunsTo(tree, 1, "Root.Done"));
    }

    // 다른 활성 상태에 켜진 task가 있으면 task 없는 잎은 끝나지 않는다.
    {
        CompletionTree tree(236);
        REQUIRE(tree.Ready());
        REQUIRE(!tree.exec.Task(tree.root, "RT").IsNull());
        CHECK(RunsTo(tree, 2, "Root.A"));
    }
}

TEST(StateTreeExec_Completion_MaskBufferBoundary) {
    // Root task 20개 뒤의 A task 15개는 다음 완료 버퍼로 넘어간다. A의 마지막 task 성공이 A만
    // 끝낸다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    constexpr uint32 RootTasks = 20;
    constexpr uint32 StateTasks = 15;
    for (const StateTreeTaskCompletionType type :
         {StateTreeTaskCompletionType::Any, StateTreeTaskCompletionType::All}) {
        CompletionTree tree(type == StateTreeTaskCompletionType::Any ? 240 : 241);
        REQUIRE(tree.Ready());
        tree.Completion(type);
        for (uint32 index = 0; index < RootTasks; ++index) {
            char storage[TaskNameBytes];
            FixedStringBuilder name{Span<char>(storage)};
            name.AppendFormat("R{}", index);
            REQUIRE(!tree.exec.Task(tree.root, name.View()).IsNull());
        }

        for (uint32 index = 0; index < StateTasks; ++index) {
            char storage[TaskNameBytes];
            FixedStringBuilder name{Span<char>(storage)};
            name.AppendFormat("A{}", index);
            const bool last = index + 1 == StateTasks;
            const Status result = type == StateTreeTaskCompletionType::All || last
                                      ? Status::Succeeded
                                      : Status::Running;
            REQUIRE(!tree.Task(name.View(), result, last ? 1 : 0).IsNull());
        }

        CHECK(RunsTo(tree, 1, "Root.A"));
        tree.exec.log.Clear();
        CHECK(RunsTo(tree, 2, "Root.Done"));
        CHECK(!tree.exec.log.Overflowed());
        CHECK(tree.exec.log.Count("R0", TestCall::ExitState) == 1);
        CHECK(tree.exec.log.Count("R19", TestCall::StateCompleted) == 1);
    }
}

TEST(StateTreeExec_Completion_GlobalTasks) {
    // 전역 task 완료는 tree를 그 결과로 멈춘다(StartGlobalFailureTasks·FailureTasks).
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    uint64 id = 250;
    for (const Status result : {Status::Succeeded, Status::Failed, Status::Stopped}) {
        CompletionTree tree(id++);
        REQUIRE(tree.Ready());
        const ObjectHandle gt = tree.exec.Task(ObjectHandle{}, "GT");
        REQUIRE(!gt.IsNull());
        tree.Probe(gt)->tickResult = result;
        REQUIRE(!tree.Task("T1", Status::Running).IsNull());
        const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            tree.exec.log.Clear();
            CHECK(run.context.Tick(0.1f) == result);
            CHECK(CallsAre(tree.exec.log, "GT.Tick T1.Exit+ GT.Exit+",
                           Calls(TestCall::Tick, TestCall::ExitState)));
            CHECK(tree.exec.log.Find("GT", TestCall::ExitState).status == result);
            CHECK(run.context.RunStatus() == Status::Unset);
            // 기록은 반복마다 쌓인다(같은 capture).
            CHECK(logs.Count(LogLevel::Debug,
                             "Global tasks completed ({Status}), stopping the tree") == id - 250);
        }

        CHECK(allocator.live == 0);
    }

    // 꺼지지 않은 완료 제외 전역 task의 완료는 tree를 멈추지 않는다.
    {
        CompletionTree tree(260);
        REQUIRE(tree.Ready());
        const ObjectHandle gt = tree.exec.Task(ObjectHandle{}, "GT");
        REQUIRE(!gt.IsNull());
        tree.Probe(gt)->tickResult = Status::Succeeded;
        tree.Probe(gt)->consideredForCompletion = false;
        REQUIRE(!tree.Task("T1", Status::Running).IsNull());
        CHECK(RunsTo(tree, 3, "Root.A"));
        CHECK(tree.exec.log.Count("GT", TestCall::Tick) == 1);
    }
}

TEST(StateTreeExec_Completion_ReentryResetsStatus) {
    // 끝난 상태가 자기로 돌아오면 새 상태라 칸이 지워진다 — task가 다시 tick한다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    CompletionTree tree(270);
    REQUIRE(tree.Ready());
    REQUIRE(!tree.Task("T1", Status::Succeeded).IsNull());
    tree.exec.Get<StateTreeTransition>(tree.toDone)->transitionEnabled = false;
    REQUIRE(!tree.exec.Goto(tree.a, Trigger::OnStateSucceeded, tree.a).IsNull());
    CHECK(RunsTo(tree, 3, "Root.A"));
    CHECK(tree.exec.log.Count("T1", TestCall::Tick) == 3);
    CHECK(tree.exec.log.Count("T1", TestCall::EnterState) == 4);
    for (uint32 nth = 0; nth < 3; ++nth) {
        CHECK(tree.exec.log.Find("T1", TestCall::Tick, nth).value == 1);
    }
}

TEST(StateTreeExec_Completion_SustainedReselectFalseTask) {
    // Sustained로 다시 들어갈 때 EnterState를 부르지 않은 task(reselect 거짓)의 칸은 결과에 들지
    // 않는다 — 다른 task의 EnterState 결과만 본다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(280);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle a1 = exec.Child(a, "A1");
    const ObjectHandle keep = exec.Task(a, "Keep");
    const ObjectHandle redo = exec.Task(a, "Redo");
    const ObjectHandle leaf = exec.Task(a1, "Leaf");
    REQUIRE(!keep.IsNull() && !redo.IsNull() && !leaf.IsNull());
    exec.Get<StateTreeState>(a)->tasksCompletion = StateTreeTaskCompletionType::All;
    exec.Get<ProbeTask>(keep)->shouldStateChangeOnReselect = false;
    exec.Get<ProbeTask>(keep)->tickResult = Status::Succeeded;
    REQUIRE(!exec.Goto(a1, Trigger::OnTick, a).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(exec.log, "Leaf.Exit= Redo.Exit= Redo.Enter= Leaf.Enter=",
                       Calls(TestCall::EnterState, TestCall::ExitState)));
        CHECK(run.context.LastTickStatus() == Status::Running);
        CHECK(exec.log.Count("Keep", TestCall::StateCompleted) == 0);
        CHECK(run.ActiveIs("Root.A.A1"));
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_Completion_ResetStatusClearsOwnBit) {
    // 완료에 드는 task가 없는 상태의 mask는 자기 bit(task 수 자리)다. ResetStatus가 그 bit도 지운다
    // (SRD31). 묶음 밖 bit는 그대로 둔다.
    constexpr uint32 FirstBit = 3;
    constexpr uint32 TaskCount = 2;
    constexpr uint32 OwnBit = 1u << (FirstBit + TaskCount);
    constexpr uint32 Outside = (1u << (FirstBit + TaskCount + 1)) | 1u;
    uint32 first = Outside;
    uint32 second = Outside;
    StateTreeTasksCompletionStatus status(&first, &second, OwnBit, FirstBit, TaskCount,
                                          StateTreeTaskCompletionType::Any);
    status.SetCompletionStatus(StateTreeTaskStatus::Succeeded);
    CHECK(status.CompletionStatus() == StateTreeTaskStatus::Succeeded);
    CHECK(status.IsCompleted());
    status.ResetStatus();
    CHECK(status.CompletionStatus() == StateTreeTaskStatus::Running);
    CHECK(!status.IsCompleted());
    CHECK(first == Outside && second == Outside);

    // task bit도 모두 지운다(완료에 들지 않는 task 포함).
    CHECK(status.SetStatusWithPriority(0, StateTreeTaskStatus::Failed) ==
          StateTreeTaskStatus::Failed);
    CHECK(status.SetStatusWithPriority(1, StateTreeTaskStatus::Stopped) ==
          StateTreeTaskStatus::Stopped);
    status.ResetStatus();
    CHECK(status.Status(0) == StateTreeTaskStatus::Running);
    CHECK(status.Status(1) == StateTreeTaskStatus::Running);
    CHECK(first == Outside && second == Outside);
}

TEST(StateTreeExec_Completion_ReentryClearsOwnBit) {
    // SRD31 실행 길: task 없는 잎 A(TryEnterState)가 켜진 task 0개 길로 끝나면 자기 bit가 선다.
    // 완료 전환으로 자식 A1에 가면 A는 완료된 소스라 새 상태로 다시 들어가며 자기 bit가 지워진다.
    // bit가 남으면 A1T가 Running인데도 A가 끝난 것으로 보여 Tick마다 전환이 되풀이된다.
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecScene exec(290);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle a1 = exec.Child(a, "A1");
    REQUIRE(!a1.IsNull() && !exec.Task(a1, "A1T").IsNull());
    exec.Get<StateTreeState>(a)->selectionBehavior = StateTreeStateSelectionBehavior::TryEnterState;
    REQUIRE(!exec.Goto(a, Trigger::OnStateSucceeded, a1).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.ActiveIs("Root.A"));
        exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(exec.log, "A1T.Enter+"));
        CHECK(run.ActiveIs("Root.A.A1"));

        exec.log.Clear();
        for (uint32 tick = 0; tick < 3; ++tick) {
            CHECK(run.context.Tick(0.1f) == Status::Running);
        }

        CHECK(CallsAre(exec.log, "A1T.Tick A1T.Tick A1T.Tick"));
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

} // namespace state_tree_exec_completion_tests_file

} // namespace rocks::test
