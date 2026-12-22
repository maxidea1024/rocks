#include "StateTreeCompileMessages.h"
#include "StateTreeNodeTestSupport.h"
#include "StateTreeParameterRefTestSupport.h"
#include "StateTreeRunParallelTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTaskInstanceData.generated.h>
#include <StateTreeTestFixtures/TestOtherSchema.generated.h>
#include <StateTreeTestFixtures/TestOtherSchema.h>

// RunParallelStateTree task의 컴파일 시험이다(Docs/Design/StateTree 11.17절, SR5c2): 부르는 에셋
// 목록, 진단, 남기는 매개변수, 저장 왕복.
namespace rocks::test {

namespace state_tree_run_parallel_compile_tests_file {

namespace {

using namespace state_tree_run_parallel_test;
using state_tree_parameter_test::AddGlobals;

constexpr int32 AssetValue = 2;
constexpr int32 OwnValue = 10;
constexpr int32 SpeedValue = 7;
constexpr Guid UnknownId{0x5354C0DE00000005ull, 1};

// template 노드 가운데 P의 instance 기본값에 든 매개변수다(없으면 nullptr).
const PropertyBag* ParametersOf(const StateTreeTemplate& templ) noexcept {
    for (uint32 index = 0; index < templ.NodeCount(); ++index) {
        const StateTreeRuntimeNode& node = templ.Node(index);
        if (node.NodeName() == "P") {
            const void* const data =
                templ.InstanceTemplates()[node.InstanceTemplateIndex().value].Data();
            return &static_cast<const StateTreeRunParallelStateTreeTaskInstanceData*>(data)
                        ->parameters;
        }
    }

    return nullptr;
}

} // namespace

// 부르는 에셋은 상태의 것 뒤에 온다. 같은 에셋은 한 번이다.
TEST(StateTreeRunParallelCompile_LinkedAssets) {
    ParallelTree tree;
    REQUIRE(tree.ready);
    tree.third = tree.scene.Tree(3);
    REQUIRE(!tree.CallAsset(tree.root, "Call", tree.third).IsNull());
    REQUIRE(!AddParallel(tree, tree.a, "P2", tree.asset).IsNull());
    REQUIRE(!AddParallel(tree, tree.a, "P3", tree.third).IsNull());
    const SharedPtr<const StateTreeTemplate> built = tree.BuildOf(tree.host);
    REQUIRE(built.Get() != nullptr && built->LinkedAssets().Size() == 2);
    CHECK(built->LinkedAssets()[0] == tree.third && built->LinkedAssets()[1] == tree.asset);
}

// 부를 수 없는 에셋이다. LinkedAsset 상태와 같은 오류다.
TEST(StateTreeRunParallelCompile_Errors) {
    enum class Case : uint8 {
        Own,
        NoSchema,
        OtherSchema
    };

    struct Row {
        Case item;
        const char* error;
        ErrorCode code;
    };

    for (const Row row :
         {Row{Case::Own, state_tree_test::LinkedToOwnAssetTemplate, ErrorCode::InvalidArgument},
          Row{Case::NoSchema, state_tree_test::LinkedAssetNoSchemaTemplate,
              ErrorCode::InvalidArgument},
          Row{Case::OtherSchema, state_tree_test::LinkedAssetSchemaTemplate,
              ErrorCode::TypeMismatch}}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ParallelTree tree;
        REQUIRE(tree.ready);
        const TypeId schema = row.item == Case::OtherSchema
                                  ? GeneratedType<state_tree_fixture::TestOtherSchema>::Id()
                                  : TypeId{};
        const ObjectHandle target = row.item == Case::Own ? tree.host : tree.scene.Tree(3, schema);
        REQUIRE(!target.IsNull() && !AddParallel(tree, tree.a, "Bad", target).IsNull());
        const auto built = tree.scene.Build(tree.host);
        REQUIRE(!built);
        CHECK(built.Error() == row.code);
        CHECK(logs.Count(LogLevel::Error, row.error) == 1);
    }
}

// 바꾼 매개변수만 instance에 남는다. 에셋과 맞지 않는 것은 알리고 뺀다.
TEST(StateTreeRunParallelCompile_Parameters) {
    enum class Case : uint8 {
        NotListed,
        Listed,
        Unknown,
        NotInAsset
    };

    for (const Case item : {Case::NotListed, Case::Listed, Case::Unknown, Case::NotInAsset}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ParallelTree tree;
        REQUIRE(tree.ready);
        tree.Use(tree.asset);
        REQUIRE(AddGlobals(tree, AssetValue) != Guid{});
        tree.Use(tree.host);
        auto& reference = tree.Get<ParallelTask>(tree.p)->stateTree;
        const BagMember members[] = {{"Value", PropertyBagPropertyType::Int32},
                                     {"Speed", PropertyBagPropertyType::Int32}};
        REQUIRE(MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members,
                        reference.parameters));
        REQUIRE(reference.parameters.SetInt64(state_tree_parameter_test::ValueName, OwnValue) &&
                reference.parameters.SetInt64(SpeedName, SpeedValue));
        if (item != Case::NotListed) {
            const Guid id = item == Case::Listed    ? ValueId
                            : item == Case::Unknown ? UnknownId
                                                    : SpeedId;
            REQUIRE(reference.parameterOverrides.TryPushBack(id));
        }

        const SharedPtr<const StateTreeTemplate> built = tree.BuildOf(tree.host);
        REQUIRE(built.Get() != nullptr);
        const PropertyBag* const parameters = ParametersOf(*built);
        REQUIRE(parameters != nullptr);
        CHECK(parameters->IsEmpty() == (item != Case::Listed));
        if (item == Case::Listed) {
            CHECK(parameters->Layout()->Descs().Size() == 1 && ValueOf(*parameters) == OwnValue);
        }

        const uint32 warnings = item == Case::Unknown || item == Case::NotInAsset ? 1u : 0u;
        CHECK(logs.Count(LogLevel::Warning, state_tree_test::ParameterOverrideTemplate) ==
              warnings);
        CHECK(logs.CountContaining(LogLevel::Warning, "") == warnings);
    }
}

// 매개변수 ref는 노드가 정할 수 없다. 알리고 뺀다.
TEST(StateTreeRunParallelCompile_ReferenceParameter) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ParallelTree tree;
    REQUIRE(tree.ready);
    const StateTreeParameterRef reference = StateTreeParameterRef::To<int32>();
    auto& own = tree.Get<ParallelTask>(tree.p)->stateTree;
    REQUIRE(state_tree_parameter_ref_test::MakeReferenceBag(
        tree, reference, tree.Get<StateTree>(tree.asset)->parameters));
    REQUIRE(state_tree_parameter_ref_test::MakeReferenceBag(tree, reference, own.parameters));
    REQUIRE(own.parameterOverrides.TryPushBack(ValueId));
    const SharedPtr<const StateTreeTemplate> built = tree.BuildOf(tree.host);
    REQUIRE(built.Get() != nullptr);
    const PropertyBag* const parameters = ParametersOf(*built);
    CHECK(parameters != nullptr && parameters->IsEmpty());
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::NodeReferenceOverrideTemplate) == 1);
}

TEST(StateTreeRunParallelCompile_PackageRoundTrip) {
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(5);
    const ObjectHandle state = scene.State(tree, "Root");
    const ObjectHandle node = scene.Node<ParallelTask>(tree, "P");
    REQUIRE(scene.AddRoot(tree, state) && scene.AddTask(state, node));
    ParallelTask& source = *scene.Get<ParallelTask>(node);
    source.stateTreeOverrideTag.id = UnknownId;
    source.copyParametersOnTick = true;
    source.copyParametersOnExitState = true;
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Int32}};
    REQUIRE(
        MakeBag(scene.registry.Types(), scene.env.allocator, members, source.stateTree.parameters));
    REQUIRE(source.stateTree.parameters.SetInt64(state_tree_parameter_test::ValueName, OwnValue));
    REQUIRE(source.stateTree.parameterOverrides.TryPushBack(ValueId));
    RootRef<Object> root;
    const StateTreeState* const loadedState = state_tree_node_test::ReloadRootState(scene, root);
    REQUIRE(loadedState != nullptr && loadedState->tasks.Size() == 1);
    const auto* const loaded =
        asset_test::Pointer<ParallelTask>(*scene.env.target, loadedState->tasks[0]);
    REQUIRE(loaded != nullptr);
    CHECK(loaded->stateTreeOverrideTag.id == UnknownId &&
          loaded->stateTree.asset.Handle().IsNull());
    CHECK(loaded->copyParametersOnTick && loaded->copyParametersOnExitState);
    CHECK(ValueOf(loaded->stateTree.parameters) == OwnValue);
    CHECK(loaded->stateTree.parameterOverrides.Size() == 1 &&
          loaded->stateTree.parameterOverrides[0] == ValueId);
}

} // namespace state_tree_run_parallel_compile_tests_file

} // namespace rocks::test
