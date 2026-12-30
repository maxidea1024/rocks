#include "StateTreeCompileMessages.h"
#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Execution/StateTreeExternalDataCollector.h>
#include <StateTreeTestFixtures/ITestContextInterface.generated.h>
#include <StateTreeTestFixtures/ITestContextInterface.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestContextValue.h>
#include <StateTreeTestFixtures/TestDerivedContextObject.generated.h>
#include <StateTreeTestFixtures/TestDerivedContextObject.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.generated.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.h>
#include <StateTreeTestFixtures/TestExternalDataTask.generated.h>
#include <StateTreeTestFixtures/TestExternalDataTask.h>
#include <StateTreeTestFixtures/TestInterfaceObject.generated.h>
#include <StateTreeTestFixtures/TestInterfaceObject.h>
#include <StateTreeTestFixtures/TestOtherSchema.generated.h>
#include <StateTreeTestFixtures/TestOtherSchema.h>
#include <StateTreeTestFixtures/TestOtherValue.generated.h>
#include <StateTreeTestFixtures/TestOtherValue.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>

// StateTree 실행 문맥의 문맥 data·외부 data 시험이다(Docs/Design/StateTree 6.7절, SR2a): 이름
// 설정과 검사, 문맥마다 한 번 수집과 결과 기억, 노드의 외부 data 읽기, 부모 문맥 생성자.
namespace rocks::test {

namespace state_tree_exec_data_tests_file {

namespace {

using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_fixture::ITestContextInterface;
using state_tree_fixture::TestContextObject;
using state_tree_fixture::TestContextValue;
using state_tree_fixture::TestDataCallback;
using state_tree_fixture::TestDerivedContextObject;
using state_tree_fixture::TestDerivedContextValue;
using state_tree_fixture::TestExternalDataTask;
using state_tree_fixture::TestInterfaceObject;
using state_tree_fixture::TestOtherSchema;
using state_tree_fixture::TestOtherValue;
using Requirement = StateTreeExternalDataRequirement;
using state_tree_fixture::ProbeTask;
using Status = StateTreeRunStatus;

// 시험 수집기가 채울 수 있는 외부 data 수다.
constexpr usize CollectorViews = 4;

// 태그 사전 보고 버퍼 크기다.
constexpr usize DictionaryReportBytes = 256;

// 여러 scene이 나눠 쓰는 문맥 서술 id다(scene 카운터 id와 겹치지 않게 높은 비트가 다르다).
constexpr Guid SharedContextId{0x5354C0DE00000000ull, 1};

// 이름 사전이다(Game·Game.Mode·Game.Mode.Fight — 부모 문맥의 태그 사전 넘기기 시험).
struct DataTestDictionary {
    DataTestDictionary() noexcept : dictionary(allocator) {
        tags::TagDictionaryBuilder builder(allocator);
        StringBuilder<DictionaryReportBytes> report(allocator);
        built = builder
                    .TryAddText(R"({ tags: [ { name: "Game" }, { name: "Game.Mode" },
                                    { name: "Game.Mode.Fight" } ] })",
                                "Test.json5")
                    .IsOk() &&
                builder.TryBuild(dictionary, report).IsOk();
    }

    Guid Id(StringView name) const noexcept {
        return dictionary.IdOf(dictionary.Find(name));
    }

    SystemAllocator allocator;
    tags::TagDictionary dictionary;
    bool built = false;
};

// 시험 형식 lease와 값·객체다(view가 빌린다 — 실행 문맥보다 오래 산다).
struct DataValues {
    explicit DataValues(state_tree_test::TreeScene& scene, ObjectHandle outer) noexcept
        : valueType(scene.registry.Types().AcquireValueType(GeneratedType<TestContextValue>::Id(),
                                                            TypeKind::Struct)),
          derivedValueType(scene.registry.Types().AcquireValueType(
              GeneratedType<TestDerivedContextValue>::Id(), TypeKind::Struct)),
          otherValueType(scene.registry.Types().AcquireValueType(
              GeneratedType<TestOtherValue>::Id(), TypeKind::Struct)),
          objectType(scene.registry.Types().Acquire(GeneratedType<TestContextObject>::Id())),
          derivedObjectType(
              scene.registry.Types().Acquire(GeneratedType<TestDerivedContextObject>::Id())),
          interfaceObjectType(
              scene.registry.Types().Acquire(GeneratedType<TestInterfaceObject>::Id())) {
        object = asset_test::Make<TestContextObject>(
            scene.registry, GeneratedType<TestContextObject>::Id(), outer, "ContextObject");
        derivedObject = asset_test::Make<TestDerivedContextObject>(
            scene.registry, GeneratedType<TestDerivedContextObject>::Id(), outer, "Derived");
        interfaceObject = asset_test::Make<TestInterfaceObject>(
            scene.registry, GeneratedType<TestInterfaceObject>::Id(), outer, "Usable");
    }

    bool Ready() const noexcept {
        return valueType && derivedValueType && otherValueType && objectType && derivedObjectType &&
               interfaceObjectType && !object.IsNull() && !derivedObject.IsNull() &&
               !interfaceObject.IsNull();
    }

    StateTreeDataView Value() noexcept {
        return StateTreeDataView::Struct(valueType.Value(), &value);
    }

    StateTreeDataView DerivedValue() noexcept {
        return StateTreeDataView::Struct(derivedValueType.Value(), &derivedValue);
    }

    StateTreeDataView OtherValue() noexcept {
        return StateTreeDataView::Struct(otherValueType.Value(), &otherValue);
    }

    StateTreeDataView Object() noexcept {
        return StateTreeDataView::Object(objectType.Value(), object);
    }

    StateTreeDataView DerivedObject() noexcept {
        return StateTreeDataView::Object(derivedObjectType.Value(), derivedObject);
    }

    StateTreeDataView InterfaceObject() noexcept {
        return StateTreeDataView::Object(interfaceObjectType.Value(), interfaceObject);
    }

    Result<TypeLease> valueType;
    Result<TypeLease> derivedValueType;
    Result<TypeLease> otherValueType;
    Result<TypeLease> objectType;
    Result<TypeLease> derivedObjectType;
    Result<TypeLease> interfaceObjectType;
    TestContextValue value;
    TestDerivedContextValue derivedValue;
    TestOtherValue otherValue;
    ObjectHandle object;
    ObjectHandle derivedObject;
    ObjectHandle interfaceObject;
};

// 정한 view를 서술 순서대로 넘기는 시험 수집기다. reenter면 수집 안에서 같은 data로 Start한다.
class TestCollector final : public StateTreeExternalDataCollector {
public:
    bool CollectExternalData(const StateTreeExecutionContext& context,
                             const StateTreeTemplate& tree, Span<const StateTreeDataDesc> descs,
                             Span<StateTreeDataView> out) noexcept override {
        (void)tree;
        ++calls;
        if (reenter) {
            StateTreeExecutionContext inner(context.InstanceData());
            reenterResult = inner.Start();
        }

        for (usize index = 0; index < descs.Size() && index < CollectorViews; ++index) {
            out[index] = views[index];
        }

        return result;
    }

    StateTreeDataView views[CollectorViews];
    bool result = true;
    bool reenter = false;
    Status reenterResult = Status::Unset;
    uint32 calls = 0;
};

// 외부 data를 읽어 기록하는 콜백이다(first는 TestContextValue struct, second는 객체 서술).
class ReadCallback final : public TestDataCallback {
public:
    void Enter(StateTreeExecutionContext& context, const StateTreeExternalDataHandle& first,
               const StateTreeExternalDataHandle& second) noexcept override {
        Read(context, first, second);
        if (clearCollector) {
            context.SetExternalDataCollector(nullptr);
        }

        if (stopFromParent) {
            StateTreeExecutionContext inner(context, context.InstanceData());
            parentStop = inner.Stop();
        }

        if (stopBare) {
            StateTreeExecutionContext bare(context.InstanceData());
            bareStop = bare.Stop();
        }
    }

    void Tick(StateTreeExecutionContext& context, const StateTreeExternalDataHandle& first,
              const StateTreeExternalDataHandle& second) noexcept override {
        Read(context, first, second);
    }

    void Read(StateTreeExecutionContext& context, const StateTreeExternalDataHandle& first,
              const StateTreeExternalDataHandle& second) noexcept {
        ++reads;
        value = first.IsValid() ? context.ExternalDataAs<TestContextValue>(first) : nullptr;
        object = second.IsValid() ? context.ExternalObject(second) : ObjectHandle{};
        unlinked = context.ExternalDataAs<TestContextValue>(StateTreeExternalDataHandle{});
        unlinkedObject = context.ExternalObject(StateTreeExternalDataHandle{});
    }

    uint32 reads = 0;
    TestContextValue* value = nullptr;
    ObjectHandle object;
    TestContextValue* unlinked = nullptr;
    ObjectHandle unlinkedObject;
    bool clearCollector = false;
    bool stopFromParent = false;
    bool stopBare = false;
    Status parentStop = Status::Unset;
    Status bareStop = Status::Unset;
};

// 뿌리 Root에 외부 data task XT 하나인 트리다.
ObjectHandle DataTaskTree(ExecScene& exec, ReadCallback& callback, TypeId first,
                          Requirement firstRequirement, TypeId second,
                          Requirement secondRequirement) noexcept {
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle task = exec.scene.Node<TestExternalDataTask>(exec.tree, "XT");
    TestExternalDataTask* data = exec.Get<TestExternalDataTask>(task);
    if (root.IsNull() || data == nullptr || !exec.scene.AddTask(root, task)) {
        return {};
    }

    data->firstType = first;
    data->firstRequirement = firstRequirement;
    data->secondType = second;
    data->secondRequirement = secondRequirement;
    data->callback = &callback;
    return root;
}

} // namespace

TEST(StateTreeExecData_ContextData) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    DataValues values(exec.scene, exec.tree);
    REQUIRE(values.Ready());
    const StateTreeExternalDataDesc descs[] = {{GeneratedType<TestContextValue>::Id(), "Value",
                                                exec.scene.NextId(), Requirement::Required},
                                               {GeneratedType<TestContextObject>::Id(), "Object",
                                                exec.scene.NextId(), Requirement::Optional},
                                               {GeneratedType<ITestContextInterface>::Id(),
                                                "Usable", exec.scene.NextId(),
                                                Requirement::Optional}};
    exec.scene.Schema(exec.tree)->contextDescs = descs;
    const ObjectHandle root = exec.Root("Root");
    REQUIRE(!exec.Task(root, "RT").IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    StateTreeExecutionContext& context = run.context;

    // 이름 설정·없는 이름·검사다.
    CHECK(!context.SetContextDataByName("Missing", values.Value()));
    CHECK(!context.ContextDataByName("Value").IsValid());
    CHECK(!context.AreContextDataViewsValid());
    CHECK(context.SetContextDataByName("Value", values.DerivedValue()));
    CHECK(context.AreContextDataViewsValid());
    CHECK(context.SetContextDataByName("Value", values.OtherValue()));
    CHECK(!context.AreContextDataViewsValid());
    CHECK(context.SetContextDataByName("Value", values.Object()));
    CHECK(!context.AreContextDataViewsValid());
    CHECK(context.SetContextDataByName("Value", values.Value()));
    CHECK(context.ContextDataByName("Value").Memory() == &values.value);
    CHECK(context.SetContextDataByName("Object", values.DerivedObject()));
    CHECK(context.AreContextDataViewsValid());
    CHECK(context.SetContextDataByName("Usable", values.Object()));
    CHECK(!context.AreContextDataViewsValid());
    CHECK(context.SetContextDataByName("Usable", values.InterfaceObject()));
    CHECK(context.AreContextDataViewsValid());
    CHECK(context.SetContextDataByName("Usable", StateTreeDataView{}));
    CHECK(context.AreContextDataViewsValid());

    // 필수가 빠지면 Start가 Error·Warning 뒤 Failed이고 실행 상태는 시작 전이다.
    CHECK(context.SetContextDataByName("Value", StateTreeDataView{}));
    CHECK(context.Start() == Status::Failed);
    CHECK(context.RunStatus() == Status::Unset);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ContextMissingTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::CollectFailedTemplate) == 1);
    CHECK(exec.log.Size() == 0);

    CHECK(context.SetContextDataByName("Value", values.Value()));
    CHECK(context.Start() == Status::Running);
    CHECK(context.Tick(0.1f) == Status::Running);

    // 수집 뒤 필수를 지우면 다음 Tick·Stop이 Failed이고 실행 상태는 그대로다.
    CHECK(context.SetContextDataByName("Value", StateTreeDataView{}));
    CHECK(context.Tick(0.1f) == Status::Failed);
    CHECK(context.RunStatus() == Status::Running);
    CHECK(context.Stop() == Status::Failed);
    CHECK(context.RunStatus() == Status::Running);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ContextMissingTemplate) == 3);

    CHECK(context.SetContextDataByName("Value", values.Value()));
    CHECK(context.Stop() == Status::Stopped);

    // frame이 없는 tree의 Tick·Stop은 검사하지 않는다.
    CHECK(context.SetContextDataByName("Value", StateTreeDataView{}));
    CHECK(context.Tick(0.1f) == Status::Unset);
    CHECK(context.Stop() == Status::Unset);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ContextMissingTemplate) == 3);
}

TEST(StateTreeExecData_ExternalData) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    DataValues values(exec.scene, exec.tree);
    REQUIRE(values.Ready());
    ReadCallback callback;
    REQUIRE(!DataTaskTree(exec, callback, GeneratedType<TestContextValue>::Id(),
                          Requirement::Required, GeneratedType<TestContextObject>::Id(),
                          Requirement::Optional)
                 .IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    TestCollector collector;
    collector.views[0] = values.Value();
    collector.views[1] = values.DerivedObject();

    // 수집기가 없으면 Error 뒤 빈 view로 이어 가 필수 때문에 실패하고, 그 결과를 기억한다.
    CHECK(run.context.Start() == Status::Failed);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NoCollectorTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::CollectFailedTemplate) == 1);
    run.context.SetExternalDataCollector(&collector);
    CHECK(run.context.Start() == Status::Failed);
    CHECK(collector.calls == 0);

    // 새 문맥은 다시 수집한다. Tick 여러 번·Stop·같은 문맥 Start에도 수집기는 한 번이다.
    {
        StateTreeExecutionContext context(run.data);
        context.SetExternalDataCollector(&collector);
        CHECK(context.Start() == Status::Running);
        CHECK(collector.calls == 1);
        CHECK(callback.reads == 1);
        CHECK(callback.value == &values.value);
        CHECK(callback.object == values.derivedObject);
        CHECK(callback.unlinked == nullptr && callback.unlinkedObject.IsNull());
        CHECK(context.Tick(0.1f) == Status::Running);
        CHECK(context.Tick(0.1f) == Status::Running);
        CHECK(callback.reads == 3);
        CHECK(context.Stop() == Status::Stopped);
        CHECK(context.Start() == Status::Running);
        CHECK(collector.calls == 1);
    }

    // 새 문맥: 선택 data가 없으면 성공하고 노드는 빈 handle을 받는다.
    collector.views[1] = StateTreeDataView{};
    {
        StateTreeExecutionContext context(run.data);
        context.SetExternalDataCollector(&collector);
        CHECK(context.Tick(0.1f) == Status::Running);
        CHECK(collector.calls == 2);
        CHECK(callback.object.IsNull() && callback.value == &values.value);
        CHECK(context.Stop() == Status::Stopped);
    }

    // 수집기가 거짓·필수 빠짐·형식 다름이면 실패하고 같은 문맥은 다시 부르지 않는다.
    const auto expectFailure = [&](bool result, StateTreeDataView first) noexcept {
        collector.result = result;
        collector.views[0] = first;
        StateTreeExecutionContext context(run.data);
        context.SetExternalDataCollector(&collector);
        const uint32 before = collector.calls;
        const bool failed = context.Start() == Status::Failed &&
                            context.Tick(0.1f) == Status::Unset &&
                            context.Start() == Status::Failed;
        collector.result = true;
        collector.views[0] = values.Value();
        return failed && collector.calls == before + 1 && context.RunStatus() == Status::Unset;
    };
    CHECK(expectFailure(false, values.Value()));
    CHECK(expectFailure(true, StateTreeDataView{}));
    CHECK(expectFailure(true, values.OtherValue()));

    // 실행 중 tree: 실패한 수집도 기억해 같은 문맥의 다음 Tick도 수집기를 부르지 않고 Failed이며
    // 실행 상태는 그대로다.
    {
        StateTreeExecutionContext starter(run.data);
        starter.SetExternalDataCollector(&collector);
        REQUIRE(starter.Start() == Status::Running);
        collector.result = false;
        StateTreeExecutionContext context(run.data);
        context.SetExternalDataCollector(&collector);
        const uint32 before = collector.calls;
        CHECK(context.Tick(0.1f) == Status::Failed);
        CHECK(context.Tick(0.1f) == Status::Failed);
        CHECK(collector.calls == before + 1);
        CHECK(context.RunStatus() == Status::Running);
        collector.result = true;
        CHECK(starter.Stop() == Status::Stopped);
    }

    // 끝난 tree(frame 없음)의 Tick·Stop은 수집기를 부르지 않는다.
    {
        StateTreeExecutionContext context(run.data);
        context.SetExternalDataCollector(&collector);
        const uint32 before = collector.calls;
        CHECK(context.Tick(0.1f) == Status::Unset);
        CHECK(context.Stop() == Status::Unset);
        CHECK(collector.calls == before);

        // 시작 상태를 못 찾으면 수집하지 않는다.
        StateTreeStartParameters parameters;
        parameters.startState = StateTreeStartStateOverride{};
        CHECK(context.Start(parameters) == Status::Failed);
        CHECK(collector.calls == before);
    }

    // 갱신 중 수집기 설정은 Error 뒤 무시된다.
    callback.clearCollector = true;
    {
        StateTreeExecutionContext context(run.data);
        context.SetExternalDataCollector(&collector);
        CHECK(context.Start() == Status::Running);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::CollectorWhileUpdatingTemplate) == 1);
        CHECK(context.Stop() == Status::Stopped);
    }

    callback.clearCollector = false;

    // 수집기 안에서 같은 data로 Start하면 Error 뒤 Failed다(바깥 수집은 이어 간다).
    collector.reenter = true;
    {
        StateTreeExecutionContext context(run.data);
        context.SetExternalDataCollector(&collector);
        CHECK(context.Start() == Status::Running);
        CHECK(collector.reenterResult == Status::Failed);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::CollectingReentryTemplate) == 1);
        CHECK(context.Stop() == Status::Stopped);
    }

    collector.reenter = false;

    // 외부 서술이 없으면 수집기를 부르지 않는다. 선택뿐이면 수집기 없이도 성공한다(Error는 남는다).
    ExecScene plain(2);
    REQUIRE(plain.scene.registered);
    REQUIRE(!plain.Task(plain.Root("Root"), "RT").IsNull());
    ExecRun plainRun(plain.Build(), plain.scene.env.allocator);
    REQUIRE(plainRun.ready);
    plainRun.context.SetExternalDataCollector(&collector);
    const uint32 plainBefore = collector.calls;
    CHECK(plainRun.context.Start() == Status::Running);
    CHECK(collector.calls == plainBefore);

    ExecScene optional(3);
    REQUIRE(optional.scene.registered);
    ReadCallback optionalCallback;
    REQUIRE(!DataTaskTree(optional, optionalCallback, GeneratedType<TestContextValue>::Id(),
                          Requirement::Optional, GeneratedType<TestContextObject>::Id(),
                          Requirement::Optional)
                 .IsNull());
    ExecRun optionalRun(optional.Build(), optional.scene.env.allocator);
    REQUIRE(optionalRun.ready);
    CHECK(optionalRun.context.Start() == Status::Running);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NoCollectorTemplate) == 2);
    CHECK(optionalCallback.reads == 1);
    CHECK(optionalCallback.value == nullptr && optionalCallback.object.IsNull());
}

TEST(StateTreeExecData_ParentContext) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    DataValues values(exec.scene, exec.tree);
    REQUIRE(values.Ready());
    const StateTreeExternalDataDesc descs[] = {
        {GeneratedType<TestContextValue>::Id(), "Value", SharedContextId, Requirement::Required}};
    exec.scene.Schema(exec.tree)->contextDescs = descs;
    ReadCallback callback;
    REQUIRE(!DataTaskTree(exec, callback, GeneratedType<TestContextValue>::Id(),
                          Requirement::Required, TypeId{}, Requirement::Required)
                 .IsNull());
    DataTestDictionary dictionary;
    REQUIRE(dictionary.built);
    ExecRun run(exec.Build(), exec.scene.env.allocator, &dictionary.dictionary);
    REQUIRE(run.ready);
    TestCollector collector;
    collector.views[0] = values.Value();
    run.context.SetExternalDataCollector(&collector);
    CHECK(run.context.SetContextDataByName("Value", values.Value()));

    // 같은 스키마의 다른 tree: 문맥 data·수집기·태그 사전을 넘긴다(수집 결과는 새로 수집한다).
    // 태그 사전은 Includes 시작 태그로 본다(사전이 없으면 Error 뒤 Failed다).
    const auto sameSchemaTree = [&](ExecScene& child, ReadCallback& childCallback) noexcept {
        child.scene.Schema(child.tree)->contextDescs = descs;
        return DataTaskTree(child, childCallback, GeneratedType<TestContextValue>::Id(),
                            Requirement::Required, TypeId{}, Requirement::Required);
    };
    ExecScene same(2);
    ReadCallback sameCallback;
    REQUIRE(same.scene.registered);
    const ObjectHandle sameRoot = sameSchemaTree(same, sameCallback);
    REQUIRE(!sameRoot.IsNull());
    same.Get<StateTreeState>(sameRoot)->tag.id = dictionary.Id("Game.Mode.Fight");
    ExecRun sameRun(same.Build(), same.scene.env.allocator);
    REQUIRE(sameRun.ready);
    {
        StateTreeExecutionContext child(run.context, sameRun.data);
        CHECK(child.ContextDataByName("Value").Memory() == &values.value);
        StateTreeStartStateOverride startState;
        startState.tag.id = dictionary.Id("Game.Mode");
        startState.match = StateTreeStateTagMatch::Includes;
        StateTreeStartParameters parameters;
        parameters.startState = startState;
        CHECK(child.Start(parameters) == Status::Running);
        CHECK(collector.calls == 1);
        CHECK(sameCallback.value == &values.value);
        CHECK(child.Stop() == Status::Stopped);
    }

    // 같은 스키마 클래스라도 문맥 서술이 다르면 Error 뒤 넘기지 않는다.
    ExecScene differ(5);
    REQUIRE(differ.scene.registered);
    const StateTreeExternalDataDesc otherDescs[] = {{GeneratedType<TestContextObject>::Id(),
                                                     "Value", differ.scene.NextId(),
                                                     Requirement::Optional}};
    differ.scene.Schema(differ.tree)->contextDescs = otherDescs;
    REQUIRE(!differ.Task(differ.Root("Root"), "RT").IsNull());
    ExecRun differRun(differ.Build(), differ.scene.env.allocator);
    REQUIRE(differRun.ready);
    {
        StateTreeExecutionContext child(run.context, differRun.data);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::DescriptionsMismatchTemplate) == 1);
        CHECK(!child.ContextDataByName("Value").IsValid());
    }

    // 스키마가 다르면 Error 뒤 문맥 data가 비어 Start가 실패한다.
    ExecScene other(3);
    REQUIRE(other.scene.registered);
    const ObjectHandle otherTree = other.scene.Tree(4, GeneratedType<TestOtherSchema>::Id());
    REQUIRE(!otherTree.IsNull());
    other.tree = otherTree;
    ReadCallback otherCallback;
    REQUIRE(!sameSchemaTree(other, otherCallback).IsNull());
    ExecRun otherRun(other.Build(), other.scene.env.allocator);
    REQUIRE(otherRun.ready);
    {
        StateTreeExecutionContext child(run.context, otherRun.data);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::SchemaMismatchTemplate) == 1);
        CHECK(!child.ContextDataByName("Value").IsValid());
        CHECK(child.Start() == Status::Failed);
    }

    // 콜백 안에서 부모 문맥으로 만든 새 문맥의 Stop은 미뤄진다(Start 끝에서 처리).
    callback.stopFromParent = true;
    CHECK(run.context.Start() == Status::Stopped);
    CHECK(callback.parentStop == Status::Running);
    callback.stopFromParent = false;

    // 부모 없이 만든 새 문맥의 Stop은 필수 문맥 data 때문에 Failed다(미뤄지지 않는다).
    callback.stopBare = true;
    CHECK(run.context.Start() == Status::Running);
    CHECK(callback.bareStop == Status::Failed);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ContextMissingTemplate) == 2);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 스키마가 완료 방식을 막으면 에셋이 All이어도 task 하나의 완료로 상태가 끝난다(6.2절).
TEST(StateTreeSchema_TasksCompletion) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    for (const bool allow : {true, false}) {
        ExecScene exec(allow ? 1 : 2);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle done = exec.Child(root, "Done");
        REQUIRE(!exec.Task(done, "DT").IsNull());
        const ObjectHandle first = exec.Task(a, "T1");
        REQUIRE(!first.IsNull() && !exec.Task(a, "T2").IsNull());
        REQUIRE(!exec.Goto(a, StateTreeTransitionTrigger::OnStateSucceeded, done).IsNull());
        exec.Get<ProbeTask>(first)->tickResult = Status::Succeeded;
        exec.Get<StateTreeState>(a)->tasksCompletion = StateTreeTaskCompletionType::All;
        exec.scene.Schema(exec.tree)->allowTasksCompletion = allow;
        ExecRun run(exec.Build(), exec.scene.env.allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs(allow ? "Root.A" : "Root.Done"));
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

} // namespace state_tree_exec_data_tests_file

} // namespace rocks::test
