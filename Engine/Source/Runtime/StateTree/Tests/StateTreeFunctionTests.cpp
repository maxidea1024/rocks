#include "StateTreeFunctionTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTreeTestFixtures/ProbeAllocatingInstanceData.generated.h>

// property function의 실행 시험이다(Docs/Design/StateTree 10.7절, SR4b1): 대상 종류마다의 값, 중첩
// 순서와 호출 횟수, 기본값에서 시작, 읽을 수 없는 입력, 할당 실패, 콜백 규칙과 겹친 범위.
namespace rocks::test {

namespace state_tree_function_tests_file {

namespace {

using namespace state_tree_function_test;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::ProbeAllocatingInstanceData;
using state_tree_test::TreeLiveAllocator;
using state_tree_test::TreeLogs;
using Behavior = StateTreeStateSelectionBehavior;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

// 실패할 할당 순번을 늘려 가는 상한이다.
constexpr uint64 MaxFailureAttempts = 64;
constexpr const char* NoSourceWarning =
    "State Tree ({Asset}) state ({State}): utility score is 0 because source data cannot be "
    "accessed";
constexpr const char* InstanceError =
    "State Tree ({Asset}) node ({Node}) instance can't be made: {Code}";
constexpr const char* NestedError =
    "State Tree ({Asset}) property function instances can't be made: {Code}";
constexpr const char* RequestInsideError =
    "State Tree ({Asset}) can't request a transition while conditions, considerations or property "
    "functions are evaluated";

} // namespace

// 대상 종류마다 입력을 복사하기 바로 앞에 부르고 그 값을 준다.
TEST(StateTreeFunction_EveryTarget) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const Guid evaluator = IdOf<ProbeEvaluator>(exec, exec.Evaluator("E"));
    const Guid global = IdOf<ProbeTask>(exec, exec.Task(ObjectHandle{}, "GT"));
    const Guid task = IdOf<ProbeTask>(exec, exec.Task(root, "RT"));
    exec.Get<StateTreeState>(root)->selectionBehavior =
        Behavior::TrySelectChildrenWithHighestUtility;
    REQUIRE(!exec.Task(a, "AT").IsNull());
    const Guid enter = IdOf<ProbeCondition>(exec, exec.EnterCondition(a, "EC", true));
    const Guid score = IdOf<ProbeConsideration>(exec, exec.Consideration(a, "N", 1.0f));
    const Guid parameters = AddParameters(exec, a, 0);
    const ObjectHandle transition = exec.Goto(a, Trigger::OnTick, a);
    const Guid leave =
        IdOf<ProbeCondition>(exec, exec.TransitionCondition(transition, "TC", false));
    REQUIRE(UseInProbe(exec, AddFunction(exec, "f1", 1, 1), evaluator));
    REQUIRE(UseInProbe(exec, AddFunction(exec, "f2", 1, 2), global));
    REQUIRE(UseInProbe(exec, AddFunction(exec, "f3", 1, 3), task));
    REQUIRE(UseInProbe(exec, AddFunction(exec, "f4", 1, 4), enter));
    REQUIRE(UseInProbe(exec, AddFunction(exec, "f5", 1, 5), score));
    REQUIRE(UseResult(exec, AddFunction(exec, "f6", 1, 6), parameters, BagValue()));
    REQUIRE(UseInProbe(exec, AddFunction(exec, "f7", 1, 7), leave));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    CHECK(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(exec.log.Find("E", TestCall::TreeStart).value == 11);
    CHECK(exec.log.Find("GT", TestCall::EnterState).value == 12);
    CHECK(exec.log.Find("RT", TestCall::EnterState).value == 13);
    CHECK(exec.log.Find("EC", TestCall::TestCondition).value == 14);
    CHECK(exec.log.Find("N", TestCall::Score).value == 15);
    CHECK(ActiveValue(run, "A") == 16);
    CHECK(exec.log.Count("f7", TestCall::Execute) == 0);
    exec.log.Clear();
    CHECK(run.context.Tick(Step) == Status::Running);
    CHECK(exec.log.Find("TC", TestCall::TestCondition).value == 17);
    // ProbeTask는 Tick에서 값을 하나 올린 뒤 기록한다.
    CHECK(exec.log.Find("RT", TestCall::Tick).value == 14);
    CHECK(exec.log.IndexOf("f3", TestCall::Execute) < exec.log.IndexOf("RT", TestCall::Tick));
    CHECK(exec.log.Count("f5", TestCall::Execute) == 0);
    CHECK(logs.logs.Pump() == 0);
    CHECK(logs.capture.count == 0);
}

// 쓰이는 함수부터 한 번씩 부르고, 부를 때마다 기본값에서 시작한다. 한 함수를 두 입력이 나눠 써도
// 한 번이다.
TEST(StateTreeFunction_Nested) {
    ExecScene exec(1);
    const ObjectHandle root = exec.Root("Root");
    const Guid globals = AddGlobals(exec, 3);
    const Guid task = IdOf<ProbeTask>(exec, exec.Task(root, "RT"));
    const Guid f = AddFunction(exec, "f");
    const Guid g = AddFunction(exec, "g", 0, 4);
    const Guid h = AddFunction(exec, "h", 1, 2);
    REQUIRE(UseInProbe(exec, f, task));
    REQUIRE(UseInFunction(exec, g, f, "left") && UseInFunction(exec, g, f, "right"));
    REQUIRE(UseInFunction(exec, h, g, "right"));
    REQUIRE(Link(exec, globals, BagValue(), g, FunctionField(exec, "left")));
    int32 live = 0;
    LastFunction(exec).liveCounter = &live;
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    CHECK(live == 1);
    TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);
        CHECK(run.context.Start() == Status::Running);
        for (uint32 round = 0; round < 3; ++round) {
            // h = 12, g = 3 * 10 + 12, f = 42 * 10 + 42.
            CHECK(CallsAre(exec.log, "h.Execute g.Execute f.Execute", Executes));
            CHECK(exec.log.Find("h", TestCall::Execute).value == 12);
            CHECK(exec.log.Find("g", TestCall::Execute).value == 42);
            // ProbeTask는 Tick에서 값을 하나 올린 뒤 기록한다.
            CHECK(exec.log.Find("RT", round == 0 ? TestCall::EnterState : TestCall::Tick).value ==
                  (round == 0 ? 462 : 463));
            exec.log.Clear();
            allocator.FailFrom(0);
            CHECK(run.context.Tick(Step) == Status::Running);
            CHECK(allocator.attempts == 0);
        }
    }

    CHECK(allocator.live == 0);
}

// 입력을 읽을 수 없는 함수와 그 결과에 기대는 함수는 부르지 않고, 그 복사만 건너뛴다(SRD77). 다른
// 함수는 그대로 부른다.
TEST(StateTreeFunction_MissingSource) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    const ObjectHandle root = exec.Root("Root");
    exec.Get<StateTreeState>(root)->selectionBehavior =
        Behavior::TrySelectChildrenWithHighestUtility;
    const ObjectHandle x = exec.Child(root, "X");
    const ObjectHandle y = exec.Child(root, "Y");
    REQUIRE(!exec.Task(x, "XT").IsNull() && !exec.Task(y, "YT").IsNull());
    const Guid parameters = AddParameters(exec, x, 7);
    const Guid score = IdOf<ProbeConsideration>(exec, exec.Consideration(x, "X", 1.0f));
    REQUIRE(!exec.Consideration(y, "Y", 0.25f).IsNull());
    const Guid f = AddFunction(exec, "f");
    const Guid g = AddFunction(exec, "g");
    REQUIRE(UseInProbe(exec, f, score) && UseInFunction(exec, g, f, "left"));
    REQUIRE(UseInFunction(exec, AddFunction(exec, "h", 1, 1), f, "right"));
    REQUIRE(Link(exec, parameters, BagValue(), g, FunctionField(exec, "right")));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    CHECK(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.Y"));
    CHECK(CallsAre(exec.log, "h.Execute Y.Score",
                   Executes | state_tree_exec_test::Calls(TestCall::Score)));
    CHECK(logs.Count(LogLevel::Warning, NoSourceWarning) == 1);

    // X가 활성이면 읽힌다: g = 7, f = 81.
    run.context.RequestTransition(StateNamed(*run.data.Template(), "X"));
    CHECK(run.context.Tick(Step) == Status::Running);
    REQUIRE(run.ActiveIs("Root.X"));
    exec.log.Clear();
    run.context.RequestTransition(StateNamed(*run.data.Template(), "Root"));
    CHECK(run.context.Tick(Step) == Status::Running);
    CHECK(run.ActiveIs("Root.X"));
    CHECK(exec.log.Find("X", TestCall::Score).value == 81);
}

// 읽을 수 없는 입력에 기대는 condition은 거짓이다.
TEST(StateTreeFunction_MissingSourceCondition) {
    ExecScene exec(1);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    REQUIRE(!exec.Task(root, "RT").IsNull() && !exec.Child(root, "B").IsNull());
    // A에 처음 들어갈 때 Root의 task instance는 아직 없다.
    const Guid task = IdOf<ProbeTask>(exec, exec.Task(root, "RT2"));
    const Guid enter = IdOf<ProbeCondition>(exec, exec.EnterCondition(a, "C", true));
    const Guid f = AddFunction(exec, "f");
    REQUIRE(UseInProbe(exec, f, enter));
    REQUIRE(Link(exec, task, ProbeField(exec, "value"), f, FunctionField(exec, "left")));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    CHECK(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(exec.log.CountCalls(TestCall::Execute) == 0);
    CHECK(exec.log.CountCalls(TestCall::TestCondition) == 0);
}

// instance를 만들지 못하면 tree가 Failed로 끝난다(SRD26). 끝내며 상태를 나갈 때 입력을 한 번 더
// 복사하므로, 계속 실패하면 두 번 알린다. 둘째 함수에서 실패하면 먼저 만든 instance도 없앤다.
TEST(StateTreeFunction_AllocationFailure) {
    for (const bool partial : {false, true}) {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ExecScene exec(1);
        const Guid task = IdOf<ProbeTask>(exec, exec.Task(exec.Root("Root"), "RT"));
        ProbeAllocatingInstanceData allocating(exec.scene.env.allocator);
        REQUIRE(allocating.payload.TryPushBack(1));
        const StateTreeBindingSegment value =
            state_tree_binding_test::Segment(state_tree_binding_test::FieldOf(
                exec.scene, GeneratedType<ProbeAllocatingInstanceData>::Id(), "value"));
        const Guid g = AddFunction(exec, "g");
        REQUIRE(g != Guid{});
        LastFunction(exec).defaults = StateTreeInstanceDefaults::Of(allocating);
        const Guid f = AddFunction(exec, "f");
        REQUIRE(f != Guid{});
        LastFunction(exec).defaults = StateTreeInstanceDefaults::Of(allocating);
        REQUIRE(Link(exec, f, value, task, ProbeField(exec, "value")));
        REQUIRE(Link(exec, g, value, f, value));
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            REQUIRE(run.context.Start() == Status::Running);
            CHECK(run.context.Tick(Step) == Status::Running);
            exec.log.Clear();
            if (partial) {
                allocator.FailOnce(2);
            } else {
                allocator.FailFrom(1);
            }

            CHECK(run.context.Tick(Step) == Status::Failed);
            allocator.FailFrom(0);
            CHECK(exec.log.CountCalls(TestCall::Execute) == (partial ? 2u : 0u));
            CHECK(logs.Count(LogLevel::Error, InstanceError) == (partial ? 1u : 2u));
        }

        CHECK(allocator.live == 0);
    }
}

// Start의 어느 할당이 실패해도(함수 범위 버퍼 포함) Failed로 끝나고 새지 않는다.
TEST(StateTreeFunction_StartAllocationFailure) {
    ExecScene exec(1);
    const Guid task = IdOf<ProbeTask>(exec, exec.Task(exec.Root("Root"), "RT"));
    REQUIRE(UseInProbe(exec, AddFunction(exec, "f", 1, 2), task));
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    TreeLiveAllocator allocator(exec.scene.env.allocator);
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxFailureAttempts && !succeeded; ++attempt) {
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready);
            allocator.FailOnce(attempt);
            const Status started = run.context.Start();
            succeeded = allocator.attempts < attempt;
            allocator.FailFrom(0);
            CHECK(started == (succeeded ? Status::Running : Status::Failed));
        }

        CHECK(allocator.live == 0);
    }

    CHECK(succeeded);
}

// Tick마다 복사하는 상태 매개변수는 그때마다 함수를 부른다.
TEST(StateTreeFunction_ParametersOnTick) {
    for (const bool onTick : {true, false}) {
        ExecScene exec(1);
        const ObjectHandle root = exec.Root("Root");
        REQUIRE(!exec.Task(root, "RT").IsNull());
        const Guid globals = AddGlobals(exec, 3);
        const Guid parameters = AddParameters(exec, root, 0);
        exec.Get<StateTreeState>(root)->copyParameterBindingsOnTick = onTick;
        const Guid f = AddFunction(exec, "f", 0, 1);
        REQUIRE(UseResult(exec, f, parameters, BagValue()));
        REQUIRE(Link(exec, globals, BagValue(), f, FunctionField(exec, "left")));
        ExecRun run(exec.Build(), exec.scene.env.allocator);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        CHECK(ActiveValue(run, "Root") == 31);
        exec.log.Clear();
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(exec.log.Count("f", TestCall::Execute) == (onTick ? 1u : 0u));
        CHECK(ActiveValue(run, "Root") == 31);
    }
}

// 전환 condition의 함수는 판정하는 event마다 그 event를 읽는다.
TEST(StateTreeFunction_TransitionEvent) {
    EventScene exec;
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle b = exec.Child(root, "B");
    REQUIRE(exec.Ready() && !exec.Task(a, "AT").IsNull() && !exec.Task(b, "BT").IsNull());
    const ObjectHandle transition =
        OnEvent(exec, a, b, EventDesc(exec.mode, GeneratedType<TestContextValue>::Id()));
    const ObjectHandle condition = exec.TransitionCondition(transition, "C", true);
    REQUIRE(!condition.IsNull());
    exec.Get<ProbeCondition>(condition)->compareValue = true;
    exec.Get<ProbeCondition>(condition)->expectedValue = 21;
    const Guid f = AddFunction(exec, "f", 0, 1);
    REQUIRE(UseInProbe(exec, f, IdOf<ProbeCondition>(exec, condition)));
    REQUIRE(FeedEvent(exec, TransitionId(exec, transition), f, FunctionField(exec, "left")));
    CHECK(TicksTo(exec, "Root.B", [&](StateTreeExecutionContext& context) noexcept {
        return Send(exec, context, exec.mode, 1) && Send(exec, context, exec.mode, 2);
    }));
    CHECK(ValuesAre(exec.log, "f", TestCall::Execute, 11, 21));
}

// 판정 중에 부르는 함수는 전환을 요청할 수 없다. 그 밖에서 부른 것은 다음 판정이 본다.
TEST(StateTreeFunction_RequestTransition) {
    for (const bool inCondition : {true, false}) {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ExecScene exec(1);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle task = exec.Task(a, "AT");
        REQUIRE(!exec.Task(exec.Child(root, "B"), "BT").IsNull());
        const ObjectHandle transition = exec.Goto(a, Trigger::OnTick, root);
        const ObjectHandle condition = exec.TransitionCondition(transition, "C", false);
        StateTreeStateHandle target;
        CallbackOf callback([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                                TestCall) noexcept {
            // task의 입력은 상태를 나갈 때도 복사하므로 한 번만 요청한다.
            if (target.IsValid()) {
                context.RequestTransition(target);
                target = StateTreeStateHandle{};
            }
        });
        REQUIRE(UseInProbe(exec, AddFunction(exec, "f", 1, 1, &callback),
                           inCondition ? IdOf<ProbeCondition>(exec, condition)
                                       : IdOf<ProbeTask>(exec, task)));
        ExecRun run(exec.Build(), exec.scene.env.allocator);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        REQUIRE(run.ActiveIs("Root.A"));
        target = StateNamed(*run.data.Template(), "B");
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(run.ActiveIs(inCondition ? "Root.A" : "Root.B"));
        CHECK(logs.Count(LogLevel::Error, RequestInsideError) == (inCondition ? 1u : 0u));
    }
}

// 함수의 콜백이 다른 노드의 입력을 다시 복사하면 그 함수들은 따로 할당한 범위를 쓴다(SRD79). 바깥
// 값은 그대로다. 함수에서 만든 약한 문맥은 instance 없이 이어진다.
TEST(StateTreeFunction_NestedScope) {
    for (const bool failing : {false, true}) {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ExecScene exec(1);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle first = exec.Task(root, "L");
        const Guid second = IdOf<ProbeTask>(exec, exec.Task(root, "M"));
        StateTreeWeakExecutionContext ofTask;
        StateTreeWeakExecutionContext ofFunction;
        bool copied = false;
        CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                              TestCall call) noexcept {
            if (call == TestCall::EnterState) {
                ofTask = context.MakeWeakExecutionContext();
            }
        });
        CallbackOf onFunction([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                                  TestCall) noexcept {
            ofFunction = context.MakeWeakExecutionContext();
            copied = false;
            static_cast<void>(ofTask.Run([&](StateTreeExecutionContext& lent) noexcept {
                copied = lent.CopyInputBindings();
            }));
        });
        exec.Get<ProbeTask>(first)->callback = &onTask;
        REQUIRE(UseInProbe(exec, AddFunction(exec, "g", 1, 2), IdOf<ProbeTask>(exec, first)));
        const Guid f = AddFunction(exec, "f", 3, 4, &onFunction);
        REQUIRE(UseInProbe(exec, f, second));
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        TreeLiveAllocator allocator(exec.scene.env.allocator);
        {
            ExecRun run(templ, allocator);
            REQUIRE(run.ready && run.context.Start() == Status::Running);
            exec.log.Clear();
            allocator.FailFrom(failing ? 1 : 0);
            const Status ticked = run.context.Tick(Step);
            // 실패하면 끝내며 상태를 나갈 때 입력을 한 번 더 복사한다.
            CHECK(allocator.attempts == (failing ? 2u : 1u));
            allocator.FailFrom(0);
            CHECK(ticked == (failing ? Status::Failed : Status::Running));
            CHECK(copied == !failing);
            CHECK(logs.Count(LogLevel::Error, NestedError) == (failing ? 2u : 0u));
            if (!failing) {
                // ProbeTask는 Tick에서 값을 하나 올린 뒤 기록한다.
                CHECK(exec.log.Find("M", TestCall::Tick).value == 35);
                CHECK(exec.log.Find("L", TestCall::Tick).value == 13);
                CHECK(CallsAre(exec.log, "g.Execute f.Execute g.Execute", Executes));
                bool ran = false;
                CHECK(ofFunction.Run([&](StateTreeExecutionContext& lent) noexcept {
                    ran = lent.CurrentNode() != nullptr &&
                          lent.InstanceDataOf(*lent.CurrentNode()) == nullptr;
                }));
                CHECK(ran);
            }
        }

        CHECK(!ofFunction.IsValid());
        // 약한 문맥은 instance data의 연결점 메모리를 붙잡는다.
        ofTask = {};
        ofFunction = {};
        CHECK(allocator.live == 0);
    }
}

// 함수가 알린 delegate의 콜백이 자기 입력을 다시 복사해도 바깥 함수들은 이어진다(같은 핵심 안에서
// 겹친 범위 — SRD79).
TEST(StateTreeFunction_NestedByDelegate) {
    DelegateScene exec;
    const ObjectHandle root = exec.Root("Root");
    StateTreeDelegateDispatcher dispatcher;
    CallbackOf onSource([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                            TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            dispatcher = DelegatesOf(context, node).first;
        }
    });
    uint32 copies = 0;
    CallbackOf onListener([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                              TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        CHECK(context.BindDelegate(DelegatesOf(context, node).listener,
                                   StateTreeDelegateCallback::CreateLambda(
                                       [&copies, &node](StateTreeExecutionContext& now) noexcept {
                                           DelegatesOf(now, node).count = 0;
                                           if (now.CopyInputBindings() &&
                                               DelegatesOf(now, node).count == 12) {
                                               ++copies;
                                           }
                                       })));
    });
    CallbackOf onFunction([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                              TestCall) noexcept { context.BroadcastDelegate(dispatcher); });
    const Guid source = exec.Add(root, "S", &onSource);
    const Guid listener = exec.Add(root, "L", &onListener);
    REQUIRE(exec.Ready() && source != Guid{} && listener != Guid{});
    REQUIRE(exec.Listen(source, "first", listener));
    REQUIRE(UseResult(exec, AddFunction(exec, "g", 1, 2), listener, exec.Field("count")));
    const Guid task = IdOf<ProbeTask>(exec, exec.Task(root, "M"));
    const Guid f = AddFunction(exec, "f", 0, 4, &onFunction);
    REQUIRE(UseInProbe(exec, f, task));
    REQUIRE(UseInFunction(exec, AddFunction(exec, "e", 0, 3), f, "left"));
    DelegateRun run(exec);
    REQUIRE(run.started);
    CHECK(copies == 1);
    CHECK(CallsAre(exec.log, "g.Execute e.Execute f.Execute g.Execute", Executes));
    CHECK(exec.log.Find("M", TestCall::EnterState).value == 34);
    CHECK(run.Stops());
}

} // namespace state_tree_function_tests_file

} // namespace rocks::test
