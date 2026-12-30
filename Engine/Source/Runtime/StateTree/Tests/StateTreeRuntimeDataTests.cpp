#include "StateTreeCompileMessages.h"
#include "StateTreeFunctionTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTreeTestFixtures/ParameterRefNodeData.generated.h>
#include <StateTreeTestFixtures/ParameterRefNodeData.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.generated.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.h>
#include <StateTreeTestFixtures/DelegateLinkData.generated.h>
#include <StateTreeTestFixtures/DelegateLinkData.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.generated.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.h>

// 노드의 실행 runtime data 시험이다(Docs/Design/StateTree 10.8절, SR4b2): 노드 종류마다, 상태에
// 드나들어도 남는 값, 실행마다 새 기본값, 스스로 끝난 뒤, 약한 문맥, 할당 실패와 쓸 수 없는 형식.
namespace rocks::test {

namespace state_tree_runtime_data_tests_file {

namespace {

using namespace state_tree_function_test;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::DelegateLinkData;
using state_tree_fixture::ParameterRefNodeData;
using state_tree_fixture::ProbeExecutionRuntimeData;
using state_tree_fixture::PropertyRefRequiredData;
using state_tree_fixture::TestStrongTask;
using state_tree_test::TreeLiveAllocator;
using state_tree_test::TreeLogs;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr int32 FirstCount = 100;
constexpr uint64 MaxFailureAttempts = 64;
// 첫 할당들은 노드를 부르기 전이다: 값의 배열과 두 값.
constexpr uint64 RuntimeDataAllocations = 3;

// node에 값이 runtime인 실행 runtime data를 주고 그 노드 id를 준다. runtime은 빌드 동안 살아 있어야
// 한다.
template <class Node>
Guid WithRuntime(ExecScene& exec, ObjectHandle handle,
                 const ProbeExecutionRuntimeData& runtime) noexcept {
    Node* node = exec.Get<Node>(handle);
    if (node == nullptr) {
        return Guid{};
    }

    node->runtimeDefaults = StateTreeInstanceDefaults::Of(runtime);
    return node->id;
}

// 노드 id의 지금 count다(값이 없으면 -1).
int32 CountOf(ExecRun& run, const Guid& id) noexcept {
    const StateTreeRuntimeNode& node = state_tree_binding_test::NodeOf(*run.data.Template(), id);
    const auto* value = static_cast<const ProbeExecutionRuntimeData*>(
        run.data.GetMutableExecutionRuntime(node.ExecutionRuntimeIndex()));
    return value != nullptr ? value->count : -1;
}

} // namespace

// 모든 종류의 노드가 가진다. 평가 노드의 것도 평가 사이에 남는다.
TEST(StateTreeRuntimeData_EveryKind) {
    ExecScene exec(1);
    ProbeExecutionRuntimeData runtime;
    runtime.count = FirstCount;
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    exec.Get<StateTreeState>(root)->selectionBehavior =
        StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
    const Guid evaluator = WithRuntime<ProbeEvaluator>(exec, exec.Evaluator("E"), runtime);
    const Guid global = WithRuntime<ProbeTask>(exec, exec.Task(ObjectHandle{}, "GT"), runtime);
    const Guid task = WithRuntime<ProbeTask>(exec, exec.Task(a, "AT"), runtime);
    const Guid enter =
        WithRuntime<ProbeCondition>(exec, exec.EnterCondition(a, "C", true), runtime);
    const Guid score =
        WithRuntime<ProbeConsideration>(exec, exec.Consideration(a, "N", 1.0f), runtime);
    const Guid plain = IdOf<ProbeTask>(exec, exec.Task(a, "Plain"));
    const Guid f = AddFunction(exec, "f");
    LastFunction(exec).runtimeDefaults = StateTreeInstanceDefaults::Of(runtime);
    REQUIRE(UseInProbe(exec, f, enter));
    REQUIRE(!exec.Goto(a, Trigger::OnTick, root).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->ExecutionRuntimeTemplates().Size() == 6);
    CHECK(!state_tree_binding_test::NodeOf(*templ, plain).ExecutionRuntimeIndex().IsValid());
    ExecRun run(templ, exec.scene.env.allocator);
    REQUIRE(run.ready);
    CHECK(CountOf(run, task) == -1);
    REQUIRE(run.context.Start() == Status::Running);
    for (int32 round = 1; round <= 3; ++round) {
        CHECK(run.ActiveIs("Root.A"));
        // 자식을 다시 고를 때마다 점수·enter condition·함수를 한 번씩 부른다.
        CHECK(CountOf(run, enter) == FirstCount + round);
        CHECK(CountOf(run, score) == FirstCount + round);
        CHECK(CountOf(run, f) == FirstCount + round);
        // evaluator는 Start에서 TreeStart와 Tick, 전역 task는 EnterState를 받고 그 뒤 Tick마다
        // 하나다.
        CHECK(CountOf(run, evaluator) == FirstCount + round + 1);
        CHECK(CountOf(run, global) == FirstCount + round);
        CHECK(run.context.Tick(Step) == Status::Running);
    }

    static_cast<void>(run.context.Stop());
    CHECK(CountOf(run, evaluator) == -1);
    // 기본값은 그대로다.
    CHECK(
        static_cast<const ProbeExecutionRuntimeData*>(templ->ExecutionRuntimeTemplates()[0].Data())
            ->count == FirstCount);
}

// 상태에 드나들어도 남고, Stop 뒤의 새 Start는 기본값에서 시작한다.
TEST(StateTreeRuntimeData_Lifetime) {
    ExecScene exec(1);
    ProbeExecutionRuntimeData runtime;
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle b = exec.Child(root, "B");
    const Guid first = WithRuntime<ProbeTask>(exec, exec.Task(a, "AT"), runtime);
    const Guid second = WithRuntime<ProbeTask>(exec, exec.Task(b, "BT"), runtime);
    REQUIRE(first != Guid{} && second != Guid{});
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        for (uint32 start = 0; start < 2; ++start) {
            REQUIRE(run.context.Start() == Status::Running);
            CHECK(CountOf(run, first) == 1 && CountOf(run, second) == 0);
            // A: Enter, Tick, Exit.
            run.context.RequestTransition(StateNamed(*templ, "B"));
            CHECK(run.context.Tick(Step) == Status::Running);
            REQUIRE(run.ActiveIs("Root.B"));
            CHECK(CountOf(run, first) == 3 && CountOf(run, second) == 1);
            run.context.RequestTransition(StateNamed(*templ, "A"));
            CHECK(run.context.Tick(Step) == Status::Running);
            REQUIRE(run.ActiveIs("Root.A"));
            CHECK(CountOf(run, first) == 4 && CountOf(run, second) == 3);
            // instance data는 다시 들어갈 때 기본값이다.
            CHECK(exec.log.Find("AT", TestCall::EnterState, 1).value == 0);
            static_cast<void>(run.context.Stop());
            CHECK(CountOf(run, first) == -1);
            exec.log.Clear();
        }
    }

    CHECK(allocator.live == 0);
}

// tree가 스스로 끝난 뒤에도 가진 쪽이 읽는다. Stop이나 다음 Start가 없앤다.
TEST(StateTreeRuntimeData_SelfFinish) {
    ExecScene exec(1);
    ProbeExecutionRuntimeData runtime;
    const ObjectHandle root = exec.Root("Root");
    const Guid task = WithRuntime<ProbeTask>(exec, exec.Task(root, "RT"), runtime);
    REQUIRE(!exec.Link(root, Trigger::OnTick, StateTreeTransitionType::Succeeded).IsNull());
    TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(exec.Build(), allocator);
        REQUIRE(run.ready);
        for (const bool stop : {true, false}) {
            REQUIRE(run.context.Start() == Status::Running);
            CHECK(CountOf(run, task) == 1);
            // Enter, Tick, Exit다.
            CHECK(run.context.Tick(Step) == Status::Succeeded);
            CHECK(!run.data.ExecutionState().hasFrame);
            CHECK(CountOf(run, task) == 3);
            if (stop) {
                static_cast<void>(run.context.Stop());
                CHECK(CountOf(run, task) == -1);
            }
        }

        REQUIRE(run.context.Start() == Status::Running);
        CHECK(CountOf(run, task) == 1);
        // 돌고 있을 때의 Start도 새 실행이다.
        CHECK(run.context.Tick(Step) == Status::Succeeded);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(CountOf(run, task) == 1);
    }

    CHECK(allocator.live == 0);
}

// 같은 template의 실행 둘은 값을 나누지 않는다.
TEST(StateTreeRuntimeData_Separate) {
    ExecScene exec(1);
    ProbeExecutionRuntimeData runtime;
    const Guid task = WithRuntime<ProbeTask>(exec, exec.Task(exec.Root("Root"), "RT"), runtime);
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    ExecRun first(templ, exec.scene.env.allocator);
    ExecRun second(templ, exec.scene.env.allocator);
    REQUIRE(first.ready && second.ready);
    REQUIRE(first.context.Start() == Status::Running);
    REQUIRE(second.context.Start() == Status::Running);
    CHECK(first.context.Tick(Step) == Status::Running);
    CHECK(CountOf(first, task) == 2 && CountOf(second, task) == 1);
}

// ExitState까지 읽히고, 평가 노드에서 만든 약한 문맥에서도 읽힌다.
TEST(StateTreeRuntimeData_Callbacks) {
    ExecScene exec(1);
    ProbeExecutionRuntimeData runtime;
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle task = exec.Task(root, "RT");
    const Guid f = AddFunction(exec, "f");
    LastFunction(exec).runtimeDefaults = StateTreeInstanceDefaults::Of(runtime);
    REQUIRE(UseInProbe(exec, f, WithRuntime<ProbeTask>(exec, task, runtime)));
    const ObjectHandle plain = exec.Task(root, "Plain");
    int32 atExit = -1;
    bool plainRead = false;
    StateTreeWeakExecutionContext weak;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call == TestCall::ExitState) {
            atExit = context.ExecutionRuntimeDataAs<ProbeExecutionRuntimeData>(node)->count;
        }
    });
    CallbackOf onFunction([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                              TestCall) noexcept { weak = context.MakeWeakExecutionContext(); });
    // 없는 노드는 nullptr다.
    CallbackOf onPlain([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                           TestCall) noexcept {
        plainRead = true;
        CHECK(context.ExecutionRuntimeDataOf(node) == nullptr);
    });
    exec.Get<ProbeTask>(plain)->callback = &onPlain;
    exec.Get<ProbeTask>(task)->callback = &onTask;
    LastFunction(exec).callback = &onFunction;
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    CHECK(run.context.Tick(Step) == Status::Running);
    int32 seen = -1;
    CHECK(weak.Run([&](StateTreeExecutionContext& context) noexcept {
        const StateTreeRuntimeNode& node = *context.CurrentNode();
        CHECK(context.InstanceDataOf(node) == nullptr);
        seen = context.ExecutionRuntimeDataAs<ProbeExecutionRuntimeData>(node)->count;
    }));
    CHECK(seen == CountOf(run, f) && seen == 2);
    static_cast<void>(run.context.Stop());
    // Enter, Tick, Exit다.
    CHECK(atExit == 3);
    CHECK(plainRead);
    CHECK(!weak.IsValid());
}

// 만들지 못하면 Start가 실패하고 남는 것이 없다. 실패 자리를 처음부터 하나씩 옮긴다.
TEST(StateTreeRuntimeData_AllocationFailure) {
    ExecScene exec(1);
    ProbeExecutionRuntimeData runtime;
    const ObjectHandle root = exec.Root("Root");
    REQUIRE(WithRuntime<ProbeTask>(exec, exec.Task(root, "RT"), runtime) != Guid{});
    REQUIRE(WithRuntime<ProbeTask>(exec, exec.Task(ObjectHandle{}, "GT"), runtime) != Guid{});
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    TreeLiveAllocator allocator(exec.scene.env.allocator);
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxFailureAttempts && !succeeded; ++attempt) {
        exec.log.Clear();
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            allocator.FailOnce(attempt);
            const Status started = run.context.Start();
            succeeded = allocator.attempts < attempt;
            allocator.FailFrom(0);
            CHECK(started == (succeeded ? Status::Running : Status::Failed));
            CHECK(run.data.ExecutionState().hasFrame == succeeded);
            if (attempt <= RuntimeDataAllocations) {
                CHECK(!succeeded && exec.log.Size() == 0);
            }
        }

        CHECK(allocator.live == 0);
    }

    CHECK(succeeded);
}

// binding이 닿지 않으므로 property ref나 delegate를 담은 형식은 Error다.
TEST(StateTreeRuntimeData_CantBind) {
    const PropertyRefRequiredData reference;
    const ParameterRefNodeData parameterReference;
    const DelegateLinkData delegate;
    const StateTreeInstanceDefaults defaults[] = {StateTreeInstanceDefaults::Of(reference),
                                                  StateTreeInstanceDefaults::Of(parameterReference),
                                                  StateTreeInstanceDefaults::Of(delegate)};
    for (const StateTreeInstanceDefaults& value : defaults) {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ExecScene exec(1);
        const ObjectHandle task = exec.Task(exec.Root("Root"), "RT");
        REQUIRE(!task.IsNull());
        exec.Get<ProbeTask>(task)->runtimeDefaults = value;
        auto built = exec.scene.Build(exec.tree);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::Unsupported);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::BoundRuntimeDataTemplate) == 1);
    }
}

// 복사할 수 없는 형식은 instance data와 같은 Error다.
TEST(StateTreeRuntimeData_CantCopy) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    const ObjectHandle task = exec.Task(exec.Root("Root"), "RT");
    REQUIRE(!task.IsNull());
    const ObjectHandle strong = exec.scene.Node<TestStrongTask>(exec.tree, "Strong");
    REQUIRE(!strong.IsNull());
    exec.Get<ProbeTask>(task)->runtimeDefaults =
        exec.Get<TestStrongTask>(strong)->InstanceDefaults();
    auto built = exec.scene.Build(exec.tree);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::Unsupported);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::CantCopyTemplate) == 1);
}

} // namespace state_tree_runtime_data_tests_file

} // namespace rocks::test
