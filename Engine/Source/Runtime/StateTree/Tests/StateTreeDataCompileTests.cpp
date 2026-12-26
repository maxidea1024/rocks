#include "StateTreeCompileMessages.h"
#include "StateTreeTestSupport.h"

#include <StateTreeTestFixtures/ITestContextInterface.generated.h>
#include <StateTreeTestFixtures/ITestContextInterface.h>
#include <StateTreeTestFixtures/TestContextEnum.generated.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestContextValue.h>
#include <StateTreeTestFixtures/TestExternalDataTask.generated.h>
#include <StateTreeTestFixtures/TestExternalDataTask.h>
#include <StateTreeTestFixtures/TestExternalDataTaskRuntime.h>
#include <StateTreeTestFixtures/TestOtherSchema.generated.h>
#include <StateTreeTestFixtures/TestOtherSchema.h>
#include <StateTreeTestFixtures/TestOtherValue.generated.h>
#include <StateTreeTestFixtures/TestOtherValue.h>

// StateTree 스키마·문맥 data·linker 컴파일 시험이다(Docs/Design/StateTree 6.7절, SR2a).
namespace rocks::test {

namespace state_tree_data_compile_tests_file {

namespace {

using state_tree_fixture::ITestContextInterface;
using state_tree_fixture::TestContextEnum;
using state_tree_fixture::TestContextObject;
using state_tree_fixture::TestContextValue;
using state_tree_fixture::TestExternalDataTask;
using state_tree_fixture::TestExternalDataTaskRuntime;
using state_tree_fixture::TestOtherSchema;
using state_tree_fixture::TestOtherValue;
using state_tree_fixture::TestSchema;
using state_tree_fixture::TestStateTask;
using state_tree_fixture::TestTaskNoInstance;
using Requirement = StateTreeExternalDataRequirement;

// 상한 시험의 문맥 data 이름 글자 수다("C" + 두 자리).
constexpr usize ContextNameBytes = 3;

// 등록되지 않은 형식 id다.
constexpr TypeId UnregisteredType{0x5352324100000000ull, 0x1ull};

// 뿌리 상태 Root 하나의 트리다(root에 그 상태).
ObjectHandle RootTree(state_tree_test::TreeScene& scene, uint64 id, ObjectHandle& root,
                      TypeId schemaType = GeneratedType<TestSchema>::Id()) noexcept {
    const ObjectHandle tree = scene.Tree(id, schemaType);
    root = scene.State(tree, "Root");
    return scene.AddRoot(tree, root) ? tree : ObjectHandle{};
}

// state에 외부 data task를 더한다(빈 형식은 연결하지 않는다).
TestExternalDataTask* AddDataTask(state_tree_test::TreeScene& scene, ObjectHandle tree,
                                  ObjectHandle state, StringView name, TypeId first,
                                  Requirement firstRequirement = Requirement::Required,
                                  TypeId second = TypeId{},
                                  Requirement secondRequirement = Requirement::Required) noexcept {
    const ObjectHandle task = scene.Node<TestExternalDataTask>(tree, name);
    TestExternalDataTask* data = scene.Get<TestExternalDataTask>(task);
    if (data == nullptr || !scene.AddTask(state, task)) {
        return nullptr;
    }

    data->firstType = first;
    data->firstRequirement = firstRequirement;
    data->secondType = second;
    data->secondRequirement = secondRequirement;
    return data;
}

// 서술 desc가 그 형식·종류·요구·handle인가.
bool SameDesc(const StateTreeDataDesc& desc, TypeId type, TypeKind kind, Requirement requirement,
              StateTreeDataSourceType source, uint16 index) noexcept {
    return desc.type == type && desc.kind == kind && desc.requirement == requirement &&
           desc.handle.source == source && desc.handle.index == index;
}

// 실행 노드 index의 외부 data task다.
const TestExternalDataTaskRuntime& DataRuntime(const StateTreeTemplate& templ,
                                               usize index) noexcept {
    return static_cast<const TestExternalDataTaskRuntime&>(templ.Node(index));
}

} // namespace

TEST(StateTreeSchema_Compile) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);

    // 스키마 없음은 첫 검사다(뿌리 상태 없음도 알리지 않는다).
    const ObjectHandle bare = scene.Tree(1, TypeId{});
    auto bareBuilt = scene.Build(bare);
    REQUIRE(!bareBuilt);
    CHECK(bareBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NoSchemaTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NoRootTemplate) == 0);

    // 받지 않는 노드 형식은 만들지 않는다: 거부한 노드는 만들면 빈 포인터를 돌려주게 해 두므로
    // "can't be created"가 없으면 CreateRuntimeNode를 부르지 않은 것이다. 받는 노드는 만들고 실패
    // 뒤 함께 소멸한다.
    ObjectHandle nodeRoot;
    const ObjectHandle nodes = RootTree(scene, 2, nodeRoot);
    REQUIRE(!nodes.IsNull());
    scene.Schema(nodes)->rejectedNodeType = GeneratedType<TestStateTask>::Id();
    REQUIRE(scene.AddTask(nodeRoot, scene.Node<TestTaskNoInstance>(nodes, "Allowed")));
    const ObjectHandle rejectedTask = scene.Node<TestStateTask>(nodes, "Rejected");
    REQUIRE(scene.AddTask(nodeRoot, rejectedTask));
    scene.Get<TestStateTask>(rejectedTask)->returnNull = true;
    auto nodeBuilt = scene.Build(nodes);
    REQUIRE(!nodeBuilt);
    CHECK(nodeBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NodeNotAllowedTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::CantCreateTemplate) == 0);
    CHECK(scene.live == 0);

    // 상태 종류와 선택 방식을 둘 다 어기면 둘 다 알린다.
    ObjectHandle restrictedRoot;
    const ObjectHandle restricted = RootTree(scene, 3, restrictedRoot);
    REQUIRE(!restricted.IsNull());
    scene.Get<StateTreeState>(restrictedRoot)->type = StateTreeStateType::Group;
    scene.Get<StateTreeState>(restrictedRoot)->selectionBehavior =
        StateTreeStateSelectionBehavior::TryEnterState;
    TestSchema* restrictedSchema = scene.Schema(restricted);
    restrictedSchema->rejectStateType = true;
    restrictedSchema->rejectedStateType = StateTreeStateType::Group;
    restrictedSchema->rejectSelection = true;
    restrictedSchema->rejectedSelection = StateTreeStateSelectionBehavior::TryEnterState;
    auto restrictedBuilt = scene.Build(restricted);
    REQUIRE(!restrictedBuilt);
    CHECK(restrictedBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::StateTypeRestrictedTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::SelectionRestrictedTemplate) == 1);

    // 다른 종류·방식은 받는다.
    restrictedSchema->rejectedStateType = StateTreeStateType::State;
    restrictedSchema->rejectedSelection = StateTreeStateSelectionBehavior::TrySelectChildrenInOrder;
    CHECK(scene.Build(restricted).IsOk());

    // 완료 방식: 스키마가 막으면 에셋이 All이어도 Any다.
    ObjectHandle completionRoot;
    const ObjectHandle completion = RootTree(scene, 4, completionRoot);
    REQUIRE(!completion.IsNull());
    scene.Get<StateTree>(completion)->globalTasksCompletion = StateTreeTaskCompletionType::All;
    scene.Get<StateTreeState>(completionRoot)->tasksCompletion = StateTreeTaskCompletionType::All;
    {
        auto allowed = scene.Build(completion);
        REQUIRE(allowed);
        CHECK(allowed.Value()->CompletionGlobalTasksControl() == StateTreeTaskCompletionType::All);
        CHECK(allowed.Value()->States()[0].completionTasksControl ==
              StateTreeTaskCompletionType::All);
        CHECK(allowed.Value()->SchemaType() == GeneratedType<TestSchema>::Id());
    }

    scene.Schema(completion)->allowTasksCompletion = false;
    {
        auto forced = scene.Build(completion);
        REQUIRE(forced);
        CHECK(forced.Value()->CompletionGlobalTasksControl() == StateTreeTaskCompletionType::Any);
        CHECK(forced.Value()->States()[0].completionTasksControl ==
              StateTreeTaskCompletionType::Any);
    }

    // template은 스키마 클래스를 가진다.
    ObjectHandle otherRoot;
    const ObjectHandle other = RootTree(scene, 5, otherRoot, GeneratedType<TestOtherSchema>::Id());
    REQUIRE(!other.IsNull());
    {
        auto built = scene.Build(other);
        REQUIRE(built);
        CHECK(built.Value()->SchemaType() == GeneratedType<TestOtherSchema>::Id());
    }

    CHECK(scene.live == 0);
}

TEST(StateTreeContextData_Compile) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);

    // 번호·handle·종류·이름 찾기다.
    const StateTreeExternalDataDesc descs[] = {
        {GeneratedType<TestContextValue>::Id(), "Value", scene.NextId(), Requirement::Required},
        {GeneratedType<TestContextObject>::Id(), "Object", scene.NextId(), Requirement::Optional},
        {GeneratedType<ITestContextInterface>::Id(), "Usable", scene.NextId(),
         Requirement::Required}};
    ObjectHandle root;
    const ObjectHandle tree = RootTree(scene, 1, root);
    REQUIRE(!tree.IsNull());
    scene.Schema(tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        const StateTreeTemplate& templ = *built.Value();
        const Span<const StateTreeDataDesc> made = templ.ContextDataDescs();
        REQUIRE(made.Size() == 3);
        CHECK(SameDesc(made[0], descs[0].type, TypeKind::Struct, Requirement::Required,
                       StateTreeDataSourceType::ContextData, 0));
        CHECK(SameDesc(made[1], descs[1].type, TypeKind::Class, Requirement::Optional,
                       StateTreeDataSourceType::ContextData, 1));
        CHECK(SameDesc(made[2], descs[2].type, TypeKind::Interface, Requirement::Required,
                       StateTreeDataSourceType::ContextData, 2));
        // 이름은 template 글자 테이블로 옮긴다.
        CHECK(made[1].name == "Object" && made[1].name.Data() != descs[1].name.Data());
        CHECK(made[2].id == descs[2].id);
        CHECK(templ.FindContextData("Usable").value == 2);
        CHECK(!templ.FindContextData("Missing").IsValid());
        CHECK(templ.ExternalDataDescs().IsEmpty());
    }

    // 서술 하나가 잘못된 트리를 짓고 실패 코드와 문구 수를 본다.
    uint64 nextTree = 10;
    const auto expectFailure = [&](Span<const StateTreeExternalDataDesc> bad, ErrorCode code,
                                   const char* message) noexcept {
        ObjectHandle badRoot;
        const ObjectHandle badTree = RootTree(scene, nextTree++, badRoot);
        if (badTree.IsNull()) {
            return false;
        }

        scene.Schema(badTree)->contextDescs = bad;
        const uint32 before = logs.Count(LogLevel::Error, message);
        auto built = scene.Build(badTree);
        return !built && built.Error() == code &&
               logs.Count(LogLevel::Error, message) == before + 1;
    };

    const StateTreeExternalDataDesc noType[] = {
        {TypeId{}, "Value", scene.NextId(), Requirement::Required}};
    CHECK(
        expectFailure(noType, ErrorCode::InvalidArgument, state_tree_test::ContextNoTypeTemplate));
    const StateTreeExternalDataDesc unregistered[] = {
        {UnregisteredType, "Value", scene.NextId(), Requirement::Required}};
    CHECK(expectFailure(unregistered, ErrorCode::NotFound,
                        state_tree_test::ContextNotRegisteredTemplate));
    const StateTreeExternalDataDesc enumType[] = {
        {GeneratedType<TestContextEnum>::Id(), "Value", scene.NextId(), Requirement::Required}};
    CHECK(expectFailure(enumType, ErrorCode::TypeMismatch, state_tree_test::ContextKindTemplate));
    const StateTreeExternalDataDesc emptyName[] = {
        {GeneratedType<TestContextValue>::Id(), "", scene.NextId(), Requirement::Required}};
    CHECK(expectFailure(emptyName, ErrorCode::InvalidArgument,
                        state_tree_test::ContextEmptyNameTemplate));
    const StateTreeExternalDataDesc sameName[] = {
        {GeneratedType<TestContextValue>::Id(), "Value", scene.NextId(), Requirement::Required},
        {GeneratedType<TestContextObject>::Id(), "Value", scene.NextId(), Requirement::Required}};
    CHECK(expectFailure(sameName, ErrorCode::InvalidArgument,
                        state_tree_test::ContextNameTwiceTemplate));
    const StateTreeExternalDataDesc emptyId[] = {
        {GeneratedType<TestContextValue>::Id(), "Value", Guid{}, Requirement::Required}};
    CHECK(expectFailure(emptyId, ErrorCode::InvalidArgument, state_tree_test::EmptyIdTemplate));

    // 상한: 문맥 data가 StateTreeMaxDataViews개를 넘는다.
    StateTreeExternalDataDesc many[StateTreeMaxDataViews + 1]{};
    CHECK(expectFailure(many, ErrorCode::CapacityExceeded, state_tree_test::DataLimitTemplate));

    // id는 종류 사이에서도 겹치지 않는다: 노드와 같은 문맥 data id(뒤 종류 문맥 data가 알린다)와
    // 상태와 같은 노드 id.
    ObjectHandle crossRoot;
    const ObjectHandle cross = RootTree(scene, 30, crossRoot);
    REQUIRE(!cross.IsNull());
    const ObjectHandle task = scene.Node<TestStateTask>(cross, "Task");
    REQUIRE(scene.AddTask(crossRoot, task));
    const StateTreeExternalDataDesc sameAsNode[] = {{GeneratedType<TestContextValue>::Id(), "Value",
                                                     scene.Get<TestStateTask>(task)->id,
                                                     Requirement::Required}};
    scene.Schema(cross)->contextDescs = sameAsNode;
    const uint32 twiceBefore = logs.Count(LogLevel::Error, state_tree_test::IdTwiceTemplate);
    auto crossBuilt = scene.Build(cross);
    REQUIRE(!crossBuilt);
    CHECK(crossBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::IdTwiceTemplate) == twiceBefore + 1);
    CHECK(logs.CountContaining(LogLevel::Error, "context data (Value) id") == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "node (Task) id") == 0);

    scene.Schema(cross)->contextDescs = Span<const StateTreeExternalDataDesc>();
    scene.Get<TestStateTask>(task)->id = scene.Get<StateTreeState>(crossRoot)->id;
    auto stateNodeBuilt = scene.Build(cross);
    REQUIRE(!stateNodeBuilt);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::IdTwiceTemplate) == twiceBefore + 2);
    CHECK(logs.CountContaining(LogLevel::Error, "node (Task) id") == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "state (Root) id") == 0);
    CHECK(scene.live == 0);
}

TEST(StateTreeLinker_Link) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const TypeId value = GeneratedType<TestContextValue>::Id();
    const TypeId object = GeneratedType<TestContextObject>::Id();
    const TypeId otherValue = GeneratedType<TestOtherValue>::Id();
    const StateTreeExternalDataDesc contextDescs[] = {
        {value, "Value", scene.NextId(), Requirement::Required}};

    // 같은 (형식, 요구)는 한 서술, 요구가 다르면 둘이다. 번호는 연결 순이고 문맥 data와 따로 센다.
    // 스키마 Link는 노드 뒤다.
    ObjectHandle root;
    const ObjectHandle tree = RootTree(scene, 1, root);
    REQUIRE(!tree.IsNull());
    scene.Schema(tree)->contextDescs = contextDescs;
    scene.Schema(tree)->linkType = otherValue;
    REQUIRE(AddDataTask(scene, tree, root, "First", value, Requirement::Required, object,
                        Requirement::Optional) != nullptr);
    REQUIRE(AddDataTask(scene, tree, root, "Second", value, Requirement::Required, value,
                        Requirement::Optional) != nullptr);
    const auto checkLinked = [&](const StateTreeTemplate& templ) noexcept {
        const Span<const StateTreeDataDesc> made = templ.ExternalDataDescs();
        bool ok = made.Size() == 4 && templ.ContextDataDescs().Size() == 1;
        ok = ok && SameDesc(made[0], value, TypeKind::Struct, Requirement::Required,
                            StateTreeDataSourceType::ExternalData, 0);
        ok = ok && SameDesc(made[1], object, TypeKind::Class, Requirement::Optional,
                            StateTreeDataSourceType::ExternalData, 1);
        ok = ok && SameDesc(made[2], value, TypeKind::Struct, Requirement::Optional,
                            StateTreeDataSourceType::ExternalData, 2);
        ok = ok && SameDesc(made[3], otherValue, TypeKind::Struct, Requirement::Required,
                            StateTreeDataSourceType::ExternalData, 3);
        ok = ok && made[0].name.IsEmpty() && made[0].id == Guid{};
        const TestExternalDataTaskRuntime& first = DataRuntime(templ, 0);
        const TestExternalDataTaskRuntime& second = DataRuntime(templ, 1);
        ok = ok && first.First().data.index == 0 && first.Second().data.index == 1;
        ok = ok && second.First().data.index == 0 && second.Second().data.index == 2;
        ok = ok && first.Second().type == object &&
             first.Second().requirement == Requirement::Optional;
        return ok && first.First().IsValid();
    };
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        CHECK(checkLinked(*built.Value()));
    }

    // 결정성: 다시 지어도 같다.
    {
        auto again = scene.Build(tree);
        REQUIRE(again);
        CHECK(checkLinked(*again.Value()));
    }

    // 미등록 형식을 노드가 전파하면 "can't be created"만이다.
    ObjectHandle missingRoot;
    const ObjectHandle missing = RootTree(scene, 2, missingRoot);
    REQUIRE(!missing.IsNull());
    REQUIRE(AddDataTask(scene, missing, missingRoot, "Missing", UnregisteredType) != nullptr);
    const uint32 createdBefore = logs.Count(LogLevel::Error, state_tree_test::CantCreateTemplate);
    auto missingBuilt = scene.Build(missing);
    REQUIRE(!missingBuilt);
    CHECK(missingBuilt.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ExternalNotRegisteredTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::CantCreateTemplate) == createdBefore + 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NodeUnresolvedTemplate) == 0);

    // enum 형식이다.
    ObjectHandle enumRoot;
    const ObjectHandle enumTree = RootTree(scene, 3, enumRoot);
    REQUIRE(!enumTree.IsNull());
    REQUIRE(AddDataTask(scene, enumTree, enumRoot, "Enum", GeneratedType<TestContextEnum>::Id()) !=
            nullptr);
    auto enumBuilt = scene.Build(enumTree);
    REQUIRE(!enumBuilt);
    CHECK(enumBuilt.Error() == ErrorCode::TypeMismatch);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ExternalKindTemplate) == 1);

    // 스키마가 거부한 형식을 노드가 무시하면 그 노드만 "failed to resolve"다(뒤 정상 노드는
    // 아니다).
    ObjectHandle rejectedRoot;
    const ObjectHandle rejected = RootTree(scene, 4, rejectedRoot);
    REQUIRE(!rejected.IsNull());
    scene.Schema(rejected)->rejectedExternalType = object;
    TestExternalDataTask* ignoring =
        AddDataTask(scene, rejected, rejectedRoot, "Ignoring", object, Requirement::Optional);
    REQUIRE(ignoring != nullptr);
    ignoring->ignoreLinkFailure = true;
    REQUIRE(AddDataTask(scene, rejected, rejectedRoot, "Fine", value) != nullptr);
    auto rejectedBuilt = scene.Build(rejected);
    REQUIRE(!rejectedBuilt);
    CHECK(rejectedBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ExternalNotAllowedTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NodeUnresolvedTemplate) == 1);
    CHECK(scene.live == 0);

    // 스키마 Link 실패와 스키마 안 연결 실패다.
    ObjectHandle schemaRoot;
    const ObjectHandle schemaFail = RootTree(scene, 5, schemaRoot);
    REQUIRE(!schemaFail.IsNull());
    scene.Schema(schemaFail)->failLink = true;
    auto schemaFailBuilt = scene.Build(schemaFail);
    REQUIRE(!schemaFailBuilt);
    CHECK(schemaFailBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::SchemaUnresolvedTemplate) == 1);
    scene.Schema(schemaFail)->failLink = false;
    scene.Schema(schemaFail)->linkType = UnregisteredType;
    auto schemaLinkBuilt = scene.Build(schemaFail);
    REQUIRE(!schemaLinkBuilt);
    CHECK(schemaLinkBuilt.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::SchemaUnresolvedTemplate) == 2);

    // 상한은 문맥 + 외부다: 문맥 63개 뒤 외부 하나는 되고 둘째는 넘친다.
    constexpr usize ContextCount = StateTreeMaxDataViews - 1;
    char names[ContextCount][ContextNameBytes];
    StateTreeExternalDataDesc full[ContextCount];
    for (usize index = 0; index < ContextCount; ++index) {
        names[index][0] = 'C';
        names[index][1] = static_cast<char>('0' + index / 10);
        names[index][2] = static_cast<char>('0' + index % 10);
        full[index] = {value, StringView(names[index], ContextNameBytes), scene.NextId(),
                       Requirement::Required};
    }

    ObjectHandle fullRoot;
    const ObjectHandle fullTree = RootTree(scene, 6, fullRoot);
    REQUIRE(!fullTree.IsNull());
    scene.Schema(fullTree)->contextDescs = full;
    REQUIRE(AddDataTask(scene, fullTree, fullRoot, "Full", value, Requirement::Required, object) !=
            nullptr);
    auto fullBuilt = scene.Build(fullTree);
    REQUIRE(!fullBuilt);
    CHECK(fullBuilt.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::DataLimitTemplate) == 1);
    CHECK(scene.live == 0);
}

} // namespace state_tree_data_compile_tests_file

} // namespace rocks::test
