#include "StateTreeCompileMessages.h"
#include "StateTreePropertyRefTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Execution/StateTreeStartParameters.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTaskInstanceData.generated.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTaskInstanceData.h>

// 전역 매개변수 실행 시험이다(Docs/Design/StateTree 8.5·8.8절, SR2c2): 기본값과 Start 인자, 배치가
// 다른 인자(같은 id의 옛 revision 포함), 자기 값으로 다시 시작, SetGlobalParameters, 노드 출력.
namespace rocks::test {

namespace state_tree_parameters_global_tests_file {

namespace {

using namespace state_tree_parameter_test;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeEvaluator;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using state_tree_fixture::TestOutputOffset;
using Status = StateTreeRunStatus;

constexpr const char* StartMismatchTemplate =
    "State Tree ({Asset}) start parameters don't match the layout of the tree's parameters. The "
    "default values are used";

constexpr int32 DefaultValue = 5;
constexpr int32 ArgumentValue = 9;
constexpr int32 ChangedValue = 20;

// revision 시험의 묶음 멤버 struct다(손으로 등록한다).
struct RevisedValue {
    int32 value = 0;
};

constexpr TypeId RevisedValueId{0x5352326332000000ull, 1};

// RevisedValue의 등록 연산이다. 묶음은 값으로 복사되므로 복사 연산이 있어야 멤버로 받는다(생성
// 코드가 채우는 칸이라 손 등록에서는 직접 둔다).
RuntimeStructOps RevisedValueOps() noexcept {
    RuntimeStructOps ops = MakeRuntimeStructOps<RevisedValue>();
    ops.copy = [](void* destination, const void* source, Allocator&) noexcept -> Result<void> {
        *static_cast<RevisedValue*>(destination) = *static_cast<const RevisedValue*>(source);
        return Result<void>::Success();
    };
    return ops;
}

// 전역 매개변수(기본값 5)를 evaluator E와 Root task T가 읽는 트리다.
struct GlobalTree {
    GlobalTree() noexcept : exec(1) {
        evaluator = exec.Evaluator("E");
        root = exec.Root("Root");
        task = exec.Task(root, "T");
        globals = AddGlobals(exec, DefaultValue);
        ready = exec.scene.registered && globals != Guid{} &&
                FeedNode(exec, globals, IdOf<ProbeEvaluator>(exec, evaluator)) &&
                FeedNode(exec, globals, IdOf<ProbeTask>(exec, task));
    }

    ExecScene exec;
    ObjectHandle evaluator;
    ObjectHandle root;
    ObjectHandle task;
    Guid globals;
    bool ready = false;
};

} // namespace

TEST(StateTreeParameters_GlobalStart) {
    GlobalTree tree;
    REQUIRE(tree.ready);
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    state_tree_fixture::TestCallLog& log = tree.exec.log;
    ExecRun run(tree.exec.Build(), tree.exec.scene.env.allocator);
    REQUIRE(run.ready);
    CHECK(run.data.GlobalParameters().IsEmpty());

    // 인자 없음: 기본값이다. 멈추면 비운다.
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(log.Find("E", TestCall::TreeStart).value == DefaultValue);
    CHECK(log.Find("T", TestCall::EnterState).value == DefaultValue);
    CHECK(ValueOf(run.data.GlobalParameters()) == DefaultValue);
    CHECK(run.context.Stop() == Status::Stopped);
    CHECK(run.data.GlobalParameters().IsEmpty());

    // 인자: Start가 사본을 만든다(부른 뒤 놓아도 된다).
    log.Clear();
    {
        PropertyBag argument;
        REQUIRE(MakeValueBag(tree.exec, ArgumentValue, argument));
        StateTreeStartParameters parameters;
        parameters.globalParameters = &argument;
        REQUIRE(run.context.Start(parameters) == Status::Running);
    }

    CHECK(log.Find("E", TestCall::TreeStart).value == ArgumentValue);
    CHECK(log.Find("T", TestCall::EnterState).value == ArgumentValue);

    // 지금 값으로 다시 시작: 멈추고 되돌려도 인자 값이 남는다.
    log.Clear();
    StateTreeStartParameters again;
    again.globalParameters = &run.data.GlobalParameters();
    REQUIRE(run.context.Start(again) == Status::Running);
    CHECK(log.Count("T", TestCall::ExitState) == 1);
    CHECK(log.Find("T", TestCall::EnterState).value == ArgumentValue);

    // 인자 없이 다시 시작하면 기본값이다.
    log.Clear();
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(log.Find("T", TestCall::EnterState).value == DefaultValue);
    CHECK(logs.Count(LogLevel::Error, StartMismatchTemplate) == 0);

    // 배치가 다른 인자: Error 뒤 기본값이다.
    log.Clear();
    const BagMember wide[] = {{"Value", PropertyBagPropertyType::Int64}};
    PropertyBag other;
    REQUIRE(MakeBag(tree.exec.scene.registry.Types(), tree.exec.scene.env.allocator, wide, other));
    REQUIRE(other.SetInt64(ValueName, ArgumentValue));
    StateTreeStartParameters mismatched;
    mismatched.globalParameters = &other;
    REQUIRE(run.context.Start(mismatched) == Status::Running);
    CHECK(log.Find("T", TestCall::EnterState).value == DefaultValue);
    CHECK(logs.Count(LogLevel::Error, StartMismatchTemplate) == 1);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 멤버 형식의 revision이 바뀌면 같은 id의 묶음이라도 배치가 다르다. 옛 묶음을 새 배치로 읽지
// 않는다.
TEST(StateTreeParameters_GlobalStartOldRevision) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    TypeRegistry& types = exec.scene.registry.Types();
    Allocator& allocator = exec.scene.env.allocator;
    TypeSchema schema;
    schema.id = RevisedValueId;
    auto registered = types.RegisterStruct(schema, RevisedValueOps());
    REQUIRE(registered);
    TypeRegistrationToken token = registered.Value();
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Int32},
                                 {"Revised", PropertyBagPropertyType::Struct, RevisedValueId}};
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle task = exec.Task(root, "T");
    const Guid globals = AddGlobals(exec, DefaultValue);
    REQUIRE(!task.IsNull() && globals != Guid{});
    REQUIRE(FeedNode(exec, globals, IdOf<ProbeTask>(exec, task)));
    {
        PropertyBag old;
        REQUIRE(MakeBag(types, allocator, members, old));
        REQUIRE(old.SetInt64(ValueName, ArgumentValue));
        auto next = types.RegisterRevision(token, schema, RevisedValueOps());
        REQUIRE(next);
        token = next.Value();
        PropertyBag current;
        REQUIRE(MakeBag(types, allocator, members, current));
        REQUIRE(current.SetInt64(ValueName, DefaultValue));
        REQUIRE(current.StructType().Id() == old.StructType().Id());
        REQUIRE(current.Layout() != old.Layout());
        exec.Get<StateTree>(exec.tree)->parameters = Move(current);

        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ExecRun run(exec.Build(), allocator);
        REQUIRE(run.ready);
        StateTreeStartParameters parameters;
        parameters.globalParameters = &old;
        REQUIRE(run.context.Start(parameters) == Status::Running);
        CHECK(exec.log.Find("T", TestCall::EnterState).value == DefaultValue);
        CHECK(logs.Count(LogLevel::Error, StartMismatchTemplate) == 1);
        const Result<void> set = run.context.SetGlobalParameters(old);
        CHECK(!set && set.Error() == ErrorCode::TypeMismatch);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    // 손으로 등록한 형식은 그것을 담은 묶음이 모두 사라진 뒤 해제한다.
    exec.Get<StateTree>(exec.tree)->parameters = PropertyBag{};
    CHECK(types.PropertyBags().Collect());
    CHECK(types.Unregister(token));
}

// 노드 instance에 든 묶음이 옛 배치면 그 안으로 가는 binding은 컴파일 오류다. 지금 배치면 잇는다.
TEST(StateTreeParameters_CompileOutdatedInstanceBag) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    TypeRegistry& types = exec.scene.registry.Types();
    Allocator& allocator = exec.scene.env.allocator;
    TypeSchema schema;
    schema.id = RevisedValueId;
    auto registered = types.RegisterStruct(schema, RevisedValueOps());
    REQUIRE(registered);
    TypeRegistrationToken token = registered.Value();
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Int32},
                                 {"Revised", PropertyBagPropertyType::Struct, RevisedValueId}};
    const ObjectHandle root = exec.Root("Root");
    const Guid globals = AddGlobals(exec, DefaultValue);
    REQUIRE(!root.IsNull() && globals != Guid{});
    {
        using HostData = StateTreeRunParallelStateTreeTaskInstanceData;
        HostData values;
        REQUIRE(MakeBag(types, allocator, members, values.parameters));
        const Guid task = state_tree_property_ref_test::AddRefTask(exec, root, "T", values);
        REQUIRE(task != Guid{});
        const StateTreeBindingSegment source = BagValue();
        const StateTreeBindingSegment target[] = {
            state_tree_binding_test::Segment(state_tree_binding_test::FieldOf(
                exec.scene, GeneratedType<HostData>::Id(), "parameters")),
            BagValue()};
        REQUIRE(state_tree_binding_test::Bind(exec.scene, exec.tree, globals,
                                              Span<const StateTreeBindingSegment>(&source, 1), task,
                                              Span<const StateTreeBindingSegment>(target)));
        CHECK(exec.scene.Build(exec.tree));

        auto next = types.RegisterRevision(token, schema, RevisedValueOps());
        REQUIRE(next);
        token = next.Value();
        PropertyBag current;
        REQUIRE(MakeBag(types, allocator, members, current));
        REQUIRE(current.Layout() != values.parameters.Layout());
        {
            state_tree_test::TreeLogs logs(LogLevel::Warning);
            LogInstallScope installed(logs.logs);
            const auto built = exec.scene.Build(exec.tree);
            REQUIRE(!built);
            CHECK(built.Error() == ErrorCode::TypeMismatch);
            CHECK(logs.Count(LogLevel::Error, state_tree_test::BagOutdatedTemplate) == 1);
        }

        values.parameters = Move(current);
        CHECK(exec.scene.Build(exec.tree));
    }

    CHECK(types.PropertyBags().Collect());
    CHECK(types.Unregister(token));
}

TEST(StateTreeParameters_GlobalSet) {
    GlobalTree tree;
    REQUIRE(tree.ready);
    state_tree_test::TreeLiveAllocator live(tree.exec.scene.env.allocator);
    state_tree_fixture::TestCallLog& log = tree.exec.log;
    PropertyBag changed;
    REQUIRE(MakeValueBag(tree.exec, ChangedValue, changed));
    const BagMember wide[] = {{"Value", PropertyBagPropertyType::Int64}};
    PropertyBag other;
    REQUIRE(MakeBag(tree.exec.scene.registry.Types(), tree.exec.scene.env.allocator, wide, other));
    ExecRun run(tree.exec.Build(), live);
    REQUIRE(run.ready);

    // frame이 없으면(시작 전·멈춘 뒤) 받지 않는다.
    Result<void> set = run.context.SetGlobalParameters(changed);
    CHECK(!set && set.Error() == ErrorCode::NotReady);
    CHECK(run.data.GlobalParameters().IsEmpty());
    REQUIRE(run.context.Start() == Status::Running);

    // 형식이 다르거나 사본을 못 만들면 값은 그대로다.
    set = run.context.SetGlobalParameters(other);
    CHECK(!set && set.Error() == ErrorCode::TypeMismatch);
    live.FailFrom(1);
    set = run.context.SetGlobalParameters(changed);
    live.FailFrom(0);
    CHECK(!set && set.Error() == ErrorCode::OutOfMemory);
    CHECK(ValueOf(run.data.GlobalParameters()) == DefaultValue);

    // 바꾼 값은 다음 복사(Tick 앞 입력 복사)부터 보인다.
    CHECK(run.context.SetGlobalParameters(changed));
    CHECK(ValueOf(run.data.GlobalParameters()) == ChangedValue);
    log.Clear();
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(log.Find("E", TestCall::Tick).value == ChangedValue + 1);
    CHECK(log.Find("T", TestCall::Tick).value == ChangedValue + 1);
    CHECK(run.context.Stop() == Status::Stopped);
    set = run.context.SetGlobalParameters(changed);
    CHECK(!set && set.Error() == ErrorCode::NotReady);
}

// 전역 노드 시작(evaluator TreeStart, 전역 task EnterState) 안에서 바꾼 값을 첫 선택(enter
// condition)과 들어가기가 읽는다.
TEST(StateTreeParameters_GlobalSetDuringStart) {
    for (const bool fromEvaluator : {true, false}) {
        GlobalTree tree;
        REQUIRE(tree.ready);
        PropertyBag changed;
        REQUIRE(MakeValueBag(tree.exec, ChangedValue, changed));
        const ObjectHandle global = tree.exec.Task(ObjectHandle{}, "GT");
        const ObjectHandle condition = tree.exec.EnterCondition(tree.root, "RC", true);
        REQUIRE(!global.IsNull() && !condition.IsNull());
        REQUIRE(FeedNode(tree.exec, tree.globals, IdOf<ProbeCondition>(tree.exec, condition)));
        if (fromEvaluator) {
            tree.exec.Get<ProbeEvaluator>(tree.evaluator)->newGlobalParameters = &changed;
        } else {
            tree.exec.Get<ProbeTask>(global)->newGlobalParameters = &changed;
        }

        ExecRun run(tree.exec.Build(), tree.exec.scene.env.allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(tree.exec.log.Find("E", TestCall::TreeStart).value == DefaultValue);
        CHECK(tree.exec.log.Find("RC", TestCall::TestCondition).value == ChangedValue);
        CHECK(tree.exec.log.Find("T", TestCall::EnterState).value == ChangedValue);
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 노드 출력(BindOutput) → 전역 매개변수: 쓴 값이 이 실행에만 남고 다시 시작하면 기본값이다.
TEST(StateTreeParameters_GlobalOutput) {
    GlobalTree tree;
    REQUIRE(tree.ready);
    REQUIRE(Link(tree.exec, tree.globals, BagValue(), IdOf<ProbeTask>(tree.exec, tree.task),
                 ProbeField(tree.exec, "result")));
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    ExecRun run(templ, tree.exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(tree.exec.log.Find("T", TestCall::EnterState).value == DefaultValue);
    CHECK(ValueOf(run.data.GlobalParameters()) == DefaultValue + TestOutputOffset);

    // Tick: 쓴 값을 다시 읽고(105) 센 값(106)의 결과를 쓴다.
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(ValueOf(run.data.GlobalParameters()) == DefaultValue + 2 * TestOutputOffset + 1);
    CHECK(ValueOf(templ->DefaultParameters()) == DefaultValue);
    CHECK(run.context.Stop() == Status::Stopped);
    tree.exec.log.Clear();
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(tree.exec.log.Find("T", TestCall::EnterState).value == DefaultValue);
    CHECK(run.context.Stop() == Status::Stopped);
}

} // namespace state_tree_parameters_global_tests_file

} // namespace rocks::test
