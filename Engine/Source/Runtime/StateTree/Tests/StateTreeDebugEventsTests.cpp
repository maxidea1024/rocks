#include "StateTreeDebugTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

// 실행 사건의 순서와 단계 시험이다(Docs/Design/StateTree 14.2·14.3절, SR8a): 시작·tick·전환·멈춤의
// 사건 열, 빈 단계, 도는 중에 건 관찰자, 요청의 종류, 끝난 tree.
#if !ROCKS_BUILD_RELEASE
namespace rocks::test {

namespace state_tree_debug_events_tests_file {

namespace {

using namespace state_tree_run_parallel_test;
using namespace state_tree_debug_test;
using state_tree_exec_test::StateNamed;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr double WorldTime = 12.5;

// Root[RT]{A[AT], B[BT]}다.
struct DebugTree : ExecScene {
    DebugTree() noexcept : ExecScene(1) {
        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        rt = Task(root, "RT");
        at = Task(a, "AT");
        bt = Task(b, "BT");
        ready = scene.registered && !rt.IsNull() && !at.IsNull() && !bt.IsNull();
    }

    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    ObjectHandle rt;
    ObjectHandle at;
    ObjectHandle bt;
    bool ready = false;
};

} // namespace

// 시작, 전환이 있는 tick, 멈춤이 내는 사건 전부다.
TEST(StateTreeDebugEvents_Order) {
    DebugTree tree;
    REQUIRE(tree.ready && !tree.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    DebugText text;
    run.data.SetDebugObserver(&text);
    run.data.SetDebugWorldTime(WorldTime);
    CHECK(run.data.DebugId() == 0);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(text.Takes("+Run >StartTree >Select(Root) >Behavior(Root) >Select(A) A.Selected <Select "
                     "<Behavior <Select >Enter Root.Entering RT.Entered Root.Entered A.Entering "
                     "AT.Entered A.Entered <Enter [Root.A] <StartTree"));
    CHECK(text.lastTime == WorldTime && text.lastHost == 0 && text.lastOwner.IsNull());
    const uint64 first = run.data.DebugId();
    CHECK(first != 0 && text.last == first);

    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(text.Takes(
        ">Tick >TickTasks >TickTasks(Root) RT.Ticked <TickTasks >TickTasks(A) AT.Ticked <TickTasks "
        "<TickTasks >TickTransitions >Trigger >Trigger(A) A>B.Evaluating >Select(Root) >Select(B) "
        "B.Selected <Select <Select A>B.Requesting <Trigger <Trigger >Apply A>B.Applying >Exit "
        "A.Exiting AT.Exited A.Exited <Exit >Enter B.Entering BT.Entered B.Entered <Enter [Root.B] "
        "<Apply <TickTransitions <Tick"));

    REQUIRE(run.context.Stop() == Status::Stopped);
    CHECK(text.Takes(">StopTree >Exit B.Exiting BT.Exited B.Exited Root.Exiting RT.Exited "
                     "Root.Exited <Exit <StopTree [] -Run(Stopped)"));
    CHECK(run.data.DebugId() == 0);

    // 다시 시작하면 새 번호다. 멈춘 tree를 또 멈추면 아무것도 내지 않는다.
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.data.DebugId() != 0 && run.data.DebugId() != first);
    REQUIRE(run.context.Stop() == Status::Stopped);
    const uint32 count = text.count;
    static_cast<void>(run.context.Stop());
    CHECK(text.count == count);
}

// 도는 중에 건 관찰자는 실행과 활성 경로를 먼저 받고 단계의 짝이 맞는다. 빈 단계는 없다.
TEST(StateTreeDebugEvents_Phases) {
    constexpr StringView Attached = "+Run [Root.A] >Tick >TickTasks >TickTasks(Root) RT.Ticked "
                                    "<TickTasks >TickTasks(A) AT.Ticked <TickTasks <TickTasks "
                                    "<Tick";
    DebugTree tree;
    REQUIRE(tree.ready);
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    const uint64 id = run.data.DebugId();
    CHECK(id != 0);
    DebugText text;
    run.data.SetDebugObserver(&text);
    CHECK(text.count == 0);
    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(text.Takes(Attached) && text.last == id);

    run.data.SetDebugObserver(nullptr);
    const uint32 count = text.count;
    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(text.count == count);

    // 같은 관찰자라도 다시 걸면 처음부터 알린다.
    run.data.SetDebugObserver(&text);
    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(text.Takes(Attached) && text.last == id);

    // 아무 일도 없는 갱신은 사건이 없다.
    const uint32 quiet = text.count;
    REQUIRE(run.context.TickTriggerTransitions() == Status::Running);
    CHECK(text.count == quiet);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 노드 밖 요청과 완료 뒤 뿌리로 돌아가기는 에셋의 전환이 아니다.
TEST(StateTreeDebugEvents_Requests) {
    DebugTree tree;
    REQUIRE(tree.ready && !tree.Goto(tree.a, Trigger::OnTick, tree.a).IsNull());
    tree.Get<ProbeTask>(tree.bt)->tickResult = Status::Succeeded;
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    DebugText text(Kinds(Kind::Transition));
    run.data.SetDebugObserver(&text);
    run.context.RequestTransition(StateNamed(*run.data.Template(), "B"));
    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(text.Takes("Root>B.Requesting* Root>B.Applying*"));
    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(text.Takes("Root>Root.Requesting* Root>Root.Applying*"));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 뒤의 높은 우선순위 요청이 앞의 것을 바꾸면 둘 다 요청으로 나오고 하나만 적용된다.
TEST(StateTreeDebugEvents_ReplacedRequest) {
    DebugTree tree;
    REQUIRE(tree.ready && !tree.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(
        !tree.Goto(tree.a, Trigger::OnTick, tree.root, StateTreeTransitionPriority::High).IsNull());
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    DebugText text(Kinds(Kind::Transition));
    run.data.SetDebugObserver(&text);
    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(text.Takes("A>B.Evaluating A>B.Requesting A>Root.Evaluating A>Root.Requesting "
                     "A>Root.Applying"));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 상태가 끝나면 끝난 상태들을 알리고, tree를 끝내는 전환은 실행의 끝까지 낸다.
TEST(StateTreeDebugEvents_Completion) {
    DebugTree tree;
    REQUIRE(
        tree.ready &&
        !tree.Link(tree.a, Trigger::OnStateSucceeded, StateTreeTransitionType::Succeeded).IsNull());
    tree.Get<ProbeTask>(tree.at)->tickResult = Status::Succeeded;
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    DebugText text(
        Kinds(Kind::Instance, Kind::State, Kind::Task, Kind::Transition, Kind::ActiveStates));
    run.data.SetDebugObserver(&text);
    CHECK(run.context.Tick(Step) == Status::Succeeded);
    CHECK(text.Takes("+Run [Root.A] RT.Ticked AT.Completed A.Completed Root.Completed "
                     "A>Succeeded.Evaluating A>Succeeded.Requesting A>Succeeded.Applying A.Exiting "
                     "AT.Exited A.Exited Root.Exiting RT.Exited Root.Exited [] -Run(Succeeded)"));
    CHECK(run.data.DebugId() == 0);
}

// 전환을 따라가 고르면 마지막에 닿은 상태만 골라졌다고 알린다.
TEST(StateTreeDebugEvents_Followed) {
    DebugTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle follow = tree.Child(tree.root, "F");
    REQUIRE(!follow.IsNull());
    tree.Get<StateTreeState>(follow)->selectionBehavior =
        StateTreeStateSelectionBehavior::TryFollowTransitions;
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, follow).IsNull());
    REQUIRE(!tree.Goto(follow, Trigger::OnTick, tree.b).IsNull());
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    DebugText text(Kinds(Kind::State));
    run.data.SetDebugObserver(&text);
    REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
    CHECK(text.Takes("B.Selected A.Exiting A.Exited B.Entering B.Entered"));
    CHECK(run.context.Stop() == Status::Stopped);
}

// task의 전환 판정은 노드를 부르기 전에 알린다.
TEST(StateTreeDebugEvents_TaskTransitions) {
    class EvaluatingObserver final : public StateTreeDebugObserver {
    public:
        explicit EvaluatingObserver(const TestCallLog& log) noexcept : log_(log) {
        }

        void OnStateTreeEvent(const Event& event) noexcept override {
            if (event.kind == Kind::Task && event.type == Type::Evaluating) {
                CHECK(log_.Count("AT", TestCall::TriggerTransitions) == count);
                ++count;
            }
        }

        uint32 count = 0;

    private:
        const TestCallLog& log_;
    };

    DebugTree tree;
    REQUIRE(tree.ready);
    tree.Get<ProbeTask>(tree.at)->shouldAffectTransitions = true;
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    EvaluatingObserver observer(tree.log);
    run.data.SetDebugObserver(&observer);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(run.context.Tick(Step) == Status::Running);
    REQUIRE(run.context.Tick(Step) == Status::Running);
    CHECK(observer.count == 2 && tree.log.Count("AT", TestCall::TriggerTransitions) == 2);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 관찰자가 있어도 노드가 불리는 순서와 결과는 같다.
TEST(StateTreeDebugEvents_SameResult) {
    DebugTree trees[2];
    DebugText text;
    for (uint32 index = 0; index < 2; ++index) {
        DebugTree& tree = trees[index];
        REQUIRE(tree.ready && !tree.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
        REQUIRE(!tree.EnterCondition(tree.b, "C", true).IsNull());
        tree.Get<ProbeTask>(tree.bt)->tickResult = Status::Failed;
        ExecRun run(tree.Build(), tree.scene.env.allocator);
        REQUIRE(run.ready);
        run.data.SetDebugObserver(index == 0 ? nullptr : &text);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
        REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.A"));
        REQUIRE(run.context.Stop() == Status::Stopped);
    }

    CHECK(text.count != 0);
    const TestCallLog& without = trees[0].log;
    const TestCallLog& with = trees[1].log;
    REQUIRE(without.Size() == with.Size() && without.Size() != 0);
    for (uint32 index = 0; index < without.Size(); ++index) {
        CHECK(with[index].Is(without[index].node, without[index].call));
        CHECK(with[index].status == without[index].status &&
              with[index].value == without[index].value);
    }
}

} // namespace state_tree_debug_events_tests_file

} // namespace rocks::test
#endif
