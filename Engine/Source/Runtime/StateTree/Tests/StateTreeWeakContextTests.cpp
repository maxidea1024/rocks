#include "StateTreeDelegateTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>

// 약한 실행 문맥 시험이다(Docs/Design/StateTree 9.13절, SR3d1): 유효한 동안, Run이 빌려주는 문맥,
// 줄임 함수, 갱신 밖의 Stop, 다시 복사.
namespace rocks::test {

namespace state_tree_weak_context_tests_file {

namespace {

using namespace state_tree_delegate_test;
using state_tree_binding_test::BindingValues;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr const char* StartUpdatingError =
    "State Tree ({Asset}) can't be started while it is updating";
constexpr const char* TickUpdatingError =
    "State Tree ({Asset}) can't be ticked while it is updating";
constexpr const char* OutsideError =
    "State Tree ({Asset}) {Function} was called outside a node callback";

// when 콜백마다 약한 문맥을 만들어 둔다.
class Catches final : public PropertyRefCallback {
public:
    explicit Catches(TestCall when = TestCall::EnterState) noexcept : when_(when) {
    }

    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              TestCall call) noexcept override {
        lastCall = call;
        if (call == TestCall::Tick) {
            ++ticks;
        }

        if (call == TestCall::ExitState) {
            ++exits;
            validInExit = weak.IsValid();
        }

        if (call == when_) {
            weak = context.MakeWeakExecutionContext();
            validInside = weak.IsValid();
            this->node = &node;
        }
    }

    StateTreeWeakExecutionContext weak;
    const StateTreeRuntimeNode* node = nullptr;
    TestCall lastCall = TestCall::EnterState;
    uint32 ticks = 0;
    uint32 exits = 0;
    bool validInside = false;
    bool validInExit = false;

private:
    TestCall when_;
};

// Root(task RT){A(task T), B}다. T의 EnterState가 caught에 약한 문맥을 둔다.
struct WeakTree : DelegateScene {
    explicit WeakTree(PropertyRefCallback* rootCallback = nullptr) noexcept {
        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        rootTask = Add(root, "RT", rootCallback);
        task = Add(a, "T", &caught);
        ready = Ready() && !a.IsNull() && !b.IsNull() && rootTask != Guid{} && task != Guid{};
    }

    Catches caught;
    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    Guid rootTask;
    Guid task;
    bool ready = false;
};

StateTreeStateHandle StateIn(const DelegateRun& run, StringView name) noexcept {
    return state_tree_exec_test::StateNamed(*run.data.Template(), name);
}

} // namespace

// 상태 task에서 만든 문맥은 그 상태의 그 실행 동안만 유효하다. 복사한 값도 같다.
TEST(StateTreeWeak_ValidState) {
    WeakTree tree;
    REQUIRE(tree.ready);
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(tree.caught.validInside);
    const StateTreeWeakExecutionContext first = tree.caught.weak;
    CHECK(first.IsValid());
    CHECK(run.Ticks("Root.A"));
    CHECK(first.IsValid());

    CHECK(first.RequestTransition(StateIn(run, "B")));
    CHECK(first.IsValid());
    CHECK(run.Ticks("Root.B"));
    // 나가기 콜백 안에서는 아직 유효하다.
    CHECK(tree.caught.exits == 1 && tree.caught.validInExit);
    CHECK(!first.IsValid());

    run.context.RequestTransition(StateIn(run, "A"));
    CHECK(run.Ticks("Root.A"));
    CHECK(!first.IsValid() && tree.caught.weak.IsValid());

    const StateTreeWeakExecutionContext second = tree.caught.weak;
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(!second.IsValid() && tree.caught.weak.IsValid());
    CHECK(run.Stops());
    CHECK(!tree.caught.weak.IsValid());
}

// 전역 task의 문맥은 상태가 바뀌어도 유효하고 실행이 끝나면 무효다.
TEST(StateTreeWeak_ValidGlobal) {
    WeakTree tree;
    REQUIRE(tree.ready);
    Catches global;
    REQUIRE(tree.Add(ObjectHandle{}, "GT", &global) != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(global.validInside);
    const StateTreeWeakExecutionContext first = global.weak;
    CHECK(first.RequestTransition(StateIn(run, "B")));
    CHECK(run.Ticks("Root.B"));
    CHECK(first.IsValid());
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(!first.IsValid() && global.weak.IsValid());
    CHECK(run.Stops());
    CHECK(!global.weak.IsValid());
}

// condition의 문맥은 고른 상태가 활성이 된 뒤부터 유효하다. 평가가 끝난 instance는 없다.
TEST(StateTreeWeak_ValidCondition) {
    WeakTree tree;
    REQUIRE(tree.ready);
    Catches entering(TestCall::TestCondition);
    Catches rejected(TestCall::TestCondition);
    REQUIRE(AddRefCondition(tree, tree.a, "CA", tree.values, &entering) != Guid{});
    REQUIRE(AddRefCondition(tree, tree.b, "CB", tree.values, &rejected) != Guid{});
    REQUIRE(!tree.EnterCondition(tree.b, "No", false).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(!entering.validInside && entering.weak.IsValid());
    bool visited = false;
    CHECK(entering.weak.Run([&](StateTreeExecutionContext& context) noexcept {
        REQUIRE(context.CurrentNode() == entering.node);
        CHECK(context.InstanceDataOf(*context.CurrentNode()) == nullptr);
        CHECK(context.CopyInputBindings());
        visited = true;
    }));
    CHECK(visited);

    run.context.RequestTransition(StateIn(run, "B"));
    CHECK(run.Ticks("Root.A"));
    REQUIRE(rejected.node != nullptr);
    CHECK(!rejected.weak.IsValid());
    CHECK(run.Stops());
    CHECK(!entering.weak.IsValid());
}

// 콜백 밖에서 만든 문맥은 instance data가 사는 동안 유효하다. 노드가 필요한 일은 하지 않는다.
TEST(StateTreeWeak_ValidOutside) {
    const StateTreeWeakExecutionContext empty;
    CHECK(!empty.IsValid() &&
          !empty.Run([](StateTreeExecutionContext&) noexcept { CHECK(false); }));

    WeakTree tree;
    REQUIRE(tree.ready);
    StateTreeWeakExecutionContext outer;
    {
        StateTreeInstanceData unready(tree.scene.env.allocator);
        StateTreeExecutionContext context(unready);
        CHECK(!context.MakeWeakExecutionContext().IsValid());
    }

    {
        DelegateRun run(tree);
        REQUIRE(run.started);
        const StateTreeWeakExecutionContext weak = run.context.MakeWeakExecutionContext();
        CHECK(weak.IsValid());
        CHECK(weak.Run([](StateTreeExecutionContext& context) noexcept {
            CHECK(context.CurrentNode() == nullptr);
        }));
        CHECK(!weak.FinishTask(StateTreeFinishTaskType::Succeeded));
        CHECK(!weak.BroadcastDelegate(StateTreeDelegateDispatcher{}));
        const Result<void> bound = weak.BindDelegate(StateTreeDelegateListener{}, {});
        CHECK(!bound && bound.Error() == ErrorCode::NotReady);
        CHECK(run.Stops());
        CHECK(weak.IsValid());
        run.data.Reset();
        CHECK(!weak.IsValid());
        REQUIRE(run.data.Initialize(tree.Build()).IsOk());
        CHECK(!weak.IsValid());
        outer = run.context.MakeWeakExecutionContext();
        CHECK(outer.IsValid());
    }

    CHECK(!outer.IsValid());
}

// Run은 노드 콜백과 같은 문맥을 빌려준다. Start와 Tick은 거부한다.
TEST(StateTreeWeak_RunOutside) {
    WeakTree tree;
    REQUIRE(tree.ready);
    DelegateRun run(tree);
    REQUIRE(run.started);
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    bool visited = false;
    CHECK(tree.caught.weak.Run([&](StateTreeExecutionContext& context) noexcept {
        REQUIRE(context.CurrentNode() == tree.caught.node);
        DelegatesOf(context, *context.CurrentNode()).count = 7;
        CHECK(context.Start() == Status::Failed);
        CHECK(context.Tick(Step) == Status::Failed);
        CHECK(context.TickTriggerTransitions() == Status::Failed);
        // 안에서 다시 Run해도 된다.
        CHECK(tree.caught.weak.Run([&](StateTreeExecutionContext& inner) noexcept {
            CHECK(DelegatesOf(inner, *inner.CurrentNode()).count == 7);
            visited = true;
        }));
        CHECK(context.Tick(Step) == Status::Failed);
    }));
    CHECK(visited);
    CHECK(logs.Count(LogLevel::Error, StartUpdatingError) == 1);
    CHECK(logs.Count(LogLevel::Error, TickUpdatingError) == 3);
    CHECK(InstanceOf<DelegateData>(run, tree.task)->count == 7);
    // 마커가 남지 않아 바깥 문맥은 그대로 돈다.
    CHECK(run.context.CurrentNode() == nullptr);
    CHECK(run.Ticks("Root.A"));
    CHECK(run.Stops());
}

// 다른 노드의 콜백 안에서 Run하면 그 노드의 콜백 안과 같다. 전환 요청은 같은 Tick이 처리한다.
TEST(StateTreeWeak_RunDuringUpdate) {
    WeakTree* scene = nullptr;
    DelegateRun* running = nullptr;
    bool act = false;
    CallbackOf other([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                         TestCall call) noexcept {
        if (call != TestCall::Tick || !act) {
            return;
        }

        act = false;
        CHECK(scene->caught.weak.Run([&](StateTreeExecutionContext& inner) noexcept {
            CHECK(inner.CurrentNode() == scene->caught.node);
            inner.RequestTransition(StateIn(*running, "B"));
        }));
        CHECK(context.CurrentNode() == &node);
    });
    WeakTree tree(&other);
    REQUIRE(tree.ready);
    scene = &tree;
    DelegateRun run(tree);
    REQUIRE(run.started);
    running = &run;
    act = true;
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());
}

// Run의 전환 요청은 TriggerTransitions 안이어도 대기열에 들어가 다음 판정이 본다.
TEST(StateTreeWeak_RunInTriggerTransitions) {
    WeakTree tree;
    REQUIRE(tree.ready);
    DelegateRun* running = nullptr;
    bool act = false;
    CallbackOf other(
        [&](StateTreeExecutionContext&, const StateTreeRuntimeNode&, TestCall call) noexcept {
            if (call == TestCall::TriggerTransitions && act) {
                act = false;
                CHECK(tree.caught.weak.RequestTransition(StateIn(*running, "B")));
            }
        });
    const ObjectHandle task = tree.Task(tree.a, "P");
    REQUIRE(!task.IsNull());
    tree.Get<ProbeTask>(task)->shouldAffectTransitions = true;
    tree.Get<ProbeTask>(task)->callback = &other;
    DelegateRun run(tree);
    REQUIRE(run.started);
    running = &run;
    act = true;
    CHECK(run.Ticks("Root.A"));
    CHECK(!act);
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());
}

// 유지 전환으로 다시 들어온 노드의 앞 문맥은 다시 유효하다(같은 상태의 같은 실행이다).
TEST(StateTreeWeak_ValidSustained) {
    WeakTree tree;
    REQUIRE(tree.ready);
    DelegateRun run(tree);
    REQUIRE(run.started);
    const StateTreeWeakExecutionContext first = tree.caught.weak;
    run.context.RequestTransition(StateIn(run, "A"));
    CHECK(run.Ticks("Root.A"));
    CHECK(tree.caught.exits == 1 && tree.caught.validInExit);
    CHECK(first.IsValid());
    CHECK(run.Stops());
}

// 전환 요청의 원본은 기억한 상태다: 그 상태가 먼저 빠지면 요청은 버려진다.
TEST(StateTreeWeak_ActionsRequestSource) {
    for (const bool fromRoot : {true, false}) {
        Catches outer;
        WeakTree tree(&outer);
        REQUIRE(tree.ready);
        const ObjectHandle c = tree.Child(tree.root, "C");
        REQUIRE(!c.IsNull());
        DelegateRun run(tree);
        REQUIRE(run.started);
        // 앞 요청이 A를 내보낸 뒤 뒤 요청을 본다.
        CHECK(run.Ticks("Root.A"));
        const StateTreeWeakExecutionContext& weak = fromRoot ? outer.weak : tree.caught.weak;
        CHECK(weak.RequestTransition(StateIn(run, "B")));
        REQUIRE(run.data.ExecutionState().pendingRequestCount == 1);
        const uint32 source = run.data.ExecutionState().pendingRequests[0].sourceStateId;
        const StateTreeActiveStates& active = run.context.ActiveStates();
        CHECK(source == active[fromRoot ? 0 : 1].id);
        CHECK(run.Ticks("Root.B"));
        CHECK(run.Stops());
        // outer는 tree의 allocator보다 오래 산다.
        outer.weak = {};
    }
}

// 갱신 밖의 Stop은 다음 Tick이 task를 갱신하지 않고 처리한다.
TEST(StateTreeWeak_RunStop) {
    WeakTree tree;
    REQUIRE(tree.ready);
    DelegateRun run(tree);
    REQUIRE(run.started);
    const auto stop = [&](Status completion) noexcept {
        CHECK(tree.caught.weak.Run([&](StateTreeExecutionContext& context) noexcept {
            CHECK(context.Stop(completion) == Status::Running);
        }));
    };
    stop(Status::Succeeded);
    CHECK(run.context.RunStatus() == Status::Running && tree.caught.exits == 0);
    CHECK(run.context.Tick(Step) == Status::Succeeded);
    CHECK(tree.caught.ticks == 0 && tree.caught.exits == 1);
    CHECK(run.context.RunStatus() == Status::Unset);

    // 그 앞에 다시 시작하거나 바로 멈추면 미룬 것은 사라진다.
    REQUIRE(run.context.Start() == Status::Running);
    stop(Status::Running);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.Ticks("Root.A"));
    stop(Status::Failed);
    CHECK(run.Stops());
    CHECK(run.context.Tick(Step) == Status::Unset);

    // 돌고 있지 않으면 미룰 것이 없다.
    CHECK(
        run.context.MakeWeakExecutionContext().Run([](StateTreeExecutionContext& context) noexcept {
            CHECK(context.Stop() == Status::Unset);
        }));
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.Ticks("Root.A"));
    CHECK(run.Stops());
}

// 알림의 콜백이 멈추기를 요청해도 나머지 콜백까지 부르고 다음 Tick이 멈춘다.
TEST(StateTreeWeak_StopInListener) {
    WeakTree tree;
    REQUIRE(tree.ready);
    Trace trace;
    CallbackOf listening([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                             TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        const DelegateData& data = DelegatesOf(context, node);
        CHECK(context.BindDelegate(data.listener,
                                   StateTreeDelegateCallback::CreateLambda(
                                       [&trace](StateTreeExecutionContext& now) noexcept {
                                           trace.Add('s');
                                           CHECK(now.Stop() == Status::Running);
                                       })));
        CHECK(context.BindDelegate(
            data.other, StateTreeDelegateCallback::CreateLambda(
                            [&trace](StateTreeExecutionContext&) noexcept { trace.Add('o'); })));
    });
    const Guid hearing = tree.Add(tree.a, "L", &listening);
    REQUIRE(hearing != Guid{} && tree.Listen(tree.task, "first", hearing));
    REQUIRE(tree.Listen(tree.task, "first", hearing, "other"));
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(tree.caught.weak.BroadcastDelegate(InstanceOf<DelegateData>(run, tree.task)->first));
    CHECK(trace.Is("so"));
    CHECK(run.context.RunStatus() == Status::Running);
    CHECK(run.context.Tick(Step) == Status::Stopped);
    CHECK(tree.caught.ticks == 0);
}

// 갱신 밖의 FinishTask·SendEvent·알림은 다음 Tick에 전환을 낸다. 무효면 거짓이고 아무 일도 없다.
TEST(StateTreeWeak_ActionsTransition) {
    enum class Act : uint8 {
        Finish,
        Event,
        Broadcast
    };

    for (const Act act : {Act::Finish, Act::Event, Act::Broadcast}) {
        WeakTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle transition =
            act == Act::Finish  ? tree.Goto(tree.a, Trigger::OnStateSucceeded, tree.b)
            : act == Act::Event ? OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode))
                                : tree.OnDelegate(tree.a, tree.b);
        REQUIRE(!transition.IsNull());
        REQUIRE(act != Act::Broadcast || tree.Hear(transition, tree.task, "second"));
        DelegateRun run(tree);
        REQUIRE(run.started);
        const StateTreeDelegateDispatcher dispatcher =
            InstanceOf<DelegateData>(run, tree.task)->second;
        const auto perform = [&]() noexcept {
            const StateTreeWeakExecutionContext& weak = tree.caught.weak;
            switch (act) {
            case Act::Finish:
                return weak.FinishTask(StateTreeFinishTaskType::Succeeded);
            case Act::Event:
                return weak.SendEvent(TagOf(tree.mode));
            default:
                return weak.BroadcastDelegate(dispatcher);
            }
        };
        CHECK(run.Ticks("Root.A"));
        CHECK(perform());
        CHECK(run.ActiveIs("Root.A"));
        CHECK(run.Ticks("Root.B"));
        CHECK(!perform());
        CHECK(!tree.caught.weak.RequestTransition(StateIn(run, "A")));
        CHECK(run.Ticks("Root.B"));
        CHECK(run.Stops());
    }
}

// 약한 문맥으로 콜백을 묶고 푼다. 콜백은 기억한 노드로 불린다.
TEST(StateTreeWeak_ActionsBind) {
    WeakTree tree;
    REQUIRE(tree.ready);
    REQUIRE(tree.Listen(tree.rootTask, "first", tree.task));
    DelegateRun run(tree);
    REQUIRE(run.started);
    Catches* const caught = &tree.caught;
    uint32 calls = 0;
    const StateTreeDelegateListener listener = InstanceOf<DelegateData>(run, tree.task)->listener;
    CHECK(caught->weak.BindDelegate(listener,
                                    StateTreeDelegateCallback::CreateLambda(
                                        [&calls, caught](StateTreeExecutionContext& now) noexcept {
                                            CHECK(now.CurrentNode() == caught->node);
                                            ++calls;
                                        })));
    // RT의 dispatcher를 RT가 아닌 문맥으로 알려도 듣는 쪽은 같다.
    const StateTreeDelegateDispatcher dispatcher =
        InstanceOf<DelegateData>(run, tree.rootTask)->first;
    CHECK(caught->weak.BroadcastDelegate(dispatcher));
    CHECK(calls == 1);
    CHECK(caught->weak.UnbindDelegate(listener));
    CHECK(caught->weak.BroadcastDelegate(dispatcher));
    CHECK(calls == 1);
    run.context.RequestTransition(StateIn(run, "B"));
    CHECK(run.Ticks("Root.B"));
    CHECK(!caught->weak.UnbindDelegate(listener));
    const Result<void> bound = caught->weak.BindDelegate(listener, {});
    CHECK(!bound && bound.Error() == ErrorCode::NotReady);
    CHECK(run.Stops());
}

// 지금 노드의 입력과 출력을 다시 복사한다.
TEST(StateTreeWeak_CopyBindings) {
    WeakTree tree;
    REQUIRE(tree.ready);
    const Guid globals = AddGlobals(tree, 1);
    PropertyRefSourceData source(tree.scene.env.allocator);
    Catches output;
    const Guid writer = AddRefTask(tree, tree.a, "W", source, &output);
    REQUIRE(globals != Guid{} && writer != Guid{});
    const StateTreeBindingSegment count[] = {tree.Field("count")};
    const StateTreeBindingSegment value[] = {BagValue()};
    const StateTreeBindingSegment result[] = {FieldSegment<PropertyRefSourceData>(tree, "result")};
    REQUIRE(BindPath(tree, tree.rootTask, Segments(count), tree.task, Segments(count)));
    REQUIRE(BindPath(tree, globals, Segments(value), writer, Segments(result)));
    DelegateRun run(tree);
    REQUIRE(run.started);

    InstanceOf<DelegateData>(run, tree.rootTask)->count = 5;
    CHECK(InstanceOf<DelegateData>(run, tree.task)->count == 0);
    CHECK(tree.caught.weak.Run([](StateTreeExecutionContext& context) noexcept {
        CHECK(context.CopyInputBindings());
        // 출력 binding이 없는 노드다.
        CHECK(context.CopyOutputBindings());
    }));
    CHECK(InstanceOf<DelegateData>(run, tree.task)->count == 5);

    CHECK(output.weak.Run([](StateTreeExecutionContext& context) noexcept {
        context.InstanceDataAs<PropertyRefSourceData>(*context.CurrentNode())->result = 9;
        CHECK(context.CopyOutputBindings());
    }));
    CHECK(ValueOf(run.data.GlobalParameters()) == 9);

    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    CHECK(!run.context.CopyInputBindings() && !run.context.CopyOutputBindings());
    CHECK(logs.Count(LogLevel::Error, OutsideError) == 2);
    CHECK(run.Stops());
}

// 문맥 data는 빌려준 문맥에 없다: 그것이 소스인 복사만 빠지고 거짓이다. 외부 data도 읽을 수 없다.
TEST(StateTreeWeak_CopyMissingSource) {
    WeakTree tree;
    REQUIRE(tree.ready);
    const StateTreeExternalDataDesc descs[] = {{GeneratedType<TestContextValue>::Id(), "Value",
                                                tree.scene.NextId(),
                                                StateTreeExternalDataRequirement::Optional}};
    tree.scene.Schema(tree.tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    BindingValues values(tree.scene.env.allocator);
    Catches caught(TestCall::Tick);
    bool ready = false;
    CallbackOf asking([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        ready = context.IsExternalDataReady();
        caught.Call(context, node, call);
    });
    const Guid source = AddRefTask(tree, tree.root, "S", values);
    const Guid target = AddRefTask(tree, tree.a, "D", values, &asking);
    REQUIRE(source != Guid{} && target != Guid{});
    const StateTreeBindingSegment from[] = {FieldSegment<TestContextValue>(tree, "value")};
    const StateTreeBindingSegment count[] = {FieldSegment<BindingValues>(tree, "count")};
    const StateTreeBindingSegment wide[] = {FieldSegment<BindingValues>(tree, "wide")};
    REQUIRE(BindPath(tree, descs[0].id, Segments(from), target, Segments(count)));
    REQUIRE(BindPath(tree, source, Segments(wide), target, Segments(wide)));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    auto type = tree.scene.registry.Types().AcquireValueType(GeneratedType<TestContextValue>::Id(),
                                                             TypeKind::Struct);
    REQUIRE(type);
    TestContextValue value;
    value.value = 3;
    ExecRun run(templ, tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready);
    REQUIRE(
        run.context.SetContextDataByName("Value", StateTreeDataView::Struct(type.Value(), &value)));
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.context.Tick(Step) == Status::Running);
    CHECK(ready);
    CHECK(InstanceOf<BindingValues>(run, target)->count == 3);

    value.value = 4;
    InstanceOf<BindingValues>(run, source)->wide = 5;
    CHECK(caught.weak.Run([](StateTreeExecutionContext& context) noexcept {
        CHECK(!context.IsExternalDataReady());
        CHECK(!context.ContextDataByName("Value").IsValid());
        CHECK(!context.CopyInputBindings());
    }));
    CHECK(InstanceOf<BindingValues>(run, target)->count == 3);
    CHECK(InstanceOf<BindingValues>(run, target)->wide == 5);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 빌려준 문맥으로도 property ref를 읽고 쓴다.
TEST(StateTreeWeak_RunPropertyRef) {
    WeakTree tree;
    REQUIRE(tree.ready);
    const Guid globals = AddGlobals(tree, 1);
    const PropertyRefData references;
    Catches caught;
    const Guid holder = AddRefTask(tree, tree.a, "H", references, &caught);
    REQUIRE(globals != Guid{} && holder != Guid{});
    const StateTreeBindingSegment value[] = {BagValue()};
    const StateTreeBindingSegment count[] = {FieldSegment<PropertyRefData>(tree, "count")};
    REQUIRE(BindPath(tree, globals, Segments(value), holder, Segments(count)));
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(caught.weak.Run([](StateTreeExecutionContext& context) noexcept {
        const StateTreePropertyRef& reference =
            context.InstanceDataAs<PropertyRefData>(*context.CurrentNode())->count;
        int32 read = 0;
        CHECK(reference.TryRead(context, read) && read == 1);
        CHECK(reference.TryWrite(context, 8));
    }));
    CHECK(ValueOf(run.data.GlobalParameters()) == 8);
    CHECK(run.Stops());
}

// 연결점을 만들지 못한 Initialize는 template 없이 남고, 약한 문맥이 남긴 것은 새지 않는다.
TEST(StateTreeWeak_AllocationFailure) {
    WeakTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    {
        StateTreeInstanceData data(allocator);
        allocator.FailFrom(1);
        const Result<void> made = data.Initialize(templ);
        CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
        CHECK(data.Template() == nullptr);
        allocator.FailFrom(0);
        REQUIRE(data.Initialize(templ).IsOk());
        StateTreeWeakExecutionContext weak =
            StateTreeExecutionContext(data).MakeWeakExecutionContext();
        CHECK(weak.IsValid());
        data.Reset();
        CHECK(!weak.IsValid());
    }

    CHECK(allocator.live == 0);
}

} // namespace state_tree_weak_context_tests_file

} // namespace rocks::test
