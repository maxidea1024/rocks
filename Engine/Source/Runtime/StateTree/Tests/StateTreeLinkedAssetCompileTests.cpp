#include "StateTreeCompileMessages.h"
#include "StateTreeLinkedAssetTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTreeTestFixtures/TestOtherSchema.generated.h>
#include <StateTreeTestFixtures/TestOtherSchema.h>

// 다른 에셋을 부르는 상태의 컴파일 시험이다(Docs/Design/StateTree 10.10절, SR4d1b): 진단, 부르는
// 에셋 목록, 매개변수, 저장 왕복.
namespace rocks::test {

namespace state_tree_linked_asset_compile_tests_file {

namespace {

using namespace state_tree_linked_asset_test;

constexpr int32 AssetValue = 2;
constexpr int32 AssetSpeed = 3;
constexpr int32 OwnValue = 10;
constexpr int32 OwnSpeed = 20;

// Root{Call → asset}이고 asset은 뿌리 하나다.
struct PairScene : AssetScene {
    PairScene() noexcept {
        root = Root("Root");
        call = CallAsset(root, "Call", asset);
        Use(asset);
        const ObjectHandle fightState = Root("Fight");
        Use(host);
        ready = Ready() && !call.IsNull() && !fightState.IsNull();
    }

    ObjectHandle root;
    ObjectHandle call;
    bool ready = false;
};

ErrorCode BuildError(AssetScene& tree) noexcept {
    auto built = tree.scene.Build(tree.host);
    return built ? ErrorCode::None : built.Error();
}

// 지금 에셋의 전역 매개변수를 {Value, Speed}로 둔다.
bool AddGlobalPair(AssetScene& tree, int32 value, int32 speed) noexcept {
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Int32},
                                 {"Speed", PropertyBagPropertyType::Int32}};
    StateTree* const data = tree.Get<StateTree>(tree.tree);
    if (!MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members,
                 data->parameters) ||
        !data->parameters.SetInt64(state_tree_parameter_test::ValueName, value) ||
        !data->parameters.SetInt64(SpeedName, speed)) {
        return false;
    }

    data->parametersId = tree.scene.NextId();
    return true;
}

// 상태 name의 매개변수 기본값이다(template 표).
const PropertyBag& DefaultsOf(const StateTreeTemplate& templ, StringView name) noexcept {
    const StateTreeStateHandle state = state_tree_exec_test::StateNamed(templ, name);
    const StateTreeInstanceValue& value =
        templ.InstanceTemplates()[templ.States()[state.index].parameterTemplateIndex.value];
    return static_cast<const StateTreeCompactParameters*>(value.Data())->parameters;
}

bool PairIs(const PropertyBag& bag, int64 value, int64 speed) noexcept {
    const auto actual = bag.GetInt64(SpeedName);
    return ValueOf(bag) == value && actual && actual.Value() == speed;
}

} // namespace

// 부를 수 없는 에셋이다: 자기 자신, 스키마 없음, 다른 스키마.
TEST(StateTreeLinkedAssetCompile_Errors) {
    enum class Case : uint8 {
        Own,
        NoSchema,
        OtherSchema
    };

    for (const Case item : {Case::Own, Case::NoSchema, Case::OtherSchema}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        PairScene tree;
        REQUIRE(tree.ready);
        const TypeId schema = item == Case::OtherSchema
                                  ? GeneratedType<state_tree_fixture::TestOtherSchema>::Id()
                                  : TypeId{};
        const ObjectHandle target = item == Case::Own ? tree.host : tree.scene.Tree(3, schema);
        REQUIRE(!target.IsNull() && tree.Point(tree.call, target));
        CHECK(BuildError(tree) ==
              (item == Case::OtherSchema ? ErrorCode::TypeMismatch : ErrorCode::InvalidArgument));
        const char* const expected = item == Case::Own ? state_tree_test::LinkedToOwnAssetTemplate
                                     : item == Case::NoSchema
                                         ? state_tree_test::LinkedAssetNoSchemaTemplate
                                         : state_tree_test::LinkedAssetSchemaTemplate;
        CHECK(logs.Count(LogLevel::Error, expected) == 1);
        CHECK(logs.CountContaining(LogLevel::Error, "") == 1);
    }
}

// 태그가 있고 매개변수에 binding이 없어야 상태 태그로 에셋을 바꿀 수 있다. 에셋도 없으면 들어갈
// 길이 없음을 알린다.
TEST(StateTreeLinkedAssetCompile_CanOverride) {
    enum class Case : uint8 {
        NoTag,
        Tagged,
        BoundTarget,
        BoundSource
    };

    for (const bool empty : {false, true}) {
        for (const Case item : {Case::NoTag, Case::Tagged, Case::BoundTarget, Case::BoundSource}) {
            state_tree_test::TreeLogs logs(LogLevel::Warning);
            LogInstallScope installed(logs.logs);
            PairScene tree;
            REQUIRE(tree.ready);
            tree.Use(tree.asset);
            REQUIRE(state_tree_parameter_test::AddGlobals(tree, AssetValue) != Guid{});
            tree.Use(tree.host);
            const Guid globals = state_tree_parameter_test::AddGlobals(tree, AssetValue);
            const ObjectHandle state =
                empty ? tree.CallAsset(tree.root, "Empty", ObjectHandle{}) : tree.call;
            const ObjectHandle task = tree.Task(state, "T");
            const Guid own = state_tree_parameter_test::AddParameters(tree, state, OwnValue);
            REQUIRE(globals != Guid{} && own != Guid{} && !task.IsNull());
            if (item != Case::NoTag) {
                tree.Get<StateTreeState>(state)->tag.id = tree.mode;
            }

            if (item == Case::BoundTarget) {
                REQUIRE(state_tree_parameter_test::FeedParameters(tree, globals, own));
            } else if (item == Case::BoundSource) {
                REQUIRE(
                    state_tree_parameter_test::FeedNode(tree, own, IdOf<ProbeTask>(tree, task)));
            }

            const SharedPtr<const StateTreeTemplate> templ = tree.BuildOf(tree.host);
            REQUIRE(templ.Get() != nullptr);
            const StateTreeStateHandle handle =
                state_tree_exec_test::StateNamed(*templ, empty ? "Empty" : "Call");
            CHECK(templ->States()[handle.index].canOverrideLinkedAsset == (item == Case::Tagged));
            const bool bound = item == Case::BoundTarget || item == Case::BoundSource;
            CHECK(logs.Count(LogLevel::Warning, state_tree_test::NoLinkedAssetTemplate) ==
                  (empty && item == Case::NoTag ? 1u : 0u));
            CHECK(logs.Count(LogLevel::Warning, state_tree_test::NoLinkedAssetBoundTemplate) ==
                  (empty && bound ? 1u : 0u));
        }
    }
}

// 에셋도 태그도 없으면 들어갈 길이 없다. 태그가 있으면 override가 채울 수 있다.
TEST(StateTreeLinkedAssetCompile_NoAsset) {
    for (const bool tagged : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        PairScene tree;
        REQUIRE(tree.ready);
        const ObjectHandle empty = tree.CallAsset(tree.root, "Empty", ObjectHandle{});
        REQUIRE(AddPair(tree, empty, OwnValue, OwnSpeed) != Guid{});
        if (tagged) {
            tree.Get<StateTreeState>(empty)->tag.id = tree.mode;
        }

        const SharedPtr<const StateTreeTemplate> built = tree.BuildOf(tree.host);
        REQUIRE(built.Get() != nullptr);
        CHECK(logs.Count(LogLevel::Warning, state_tree_test::NoLinkedAssetTemplate) ==
              (tagged ? 0u : 1u));
        CHECK(logs.CountContaining(LogLevel::Warning, "") == (tagged ? 0u : 1u));
        CHECK(!built->States()[2].linkedAssetIndex.IsValid());
        // 채울 에셋을 모르므로 자기 매개변수를 그대로 쓴다.
        CHECK(PairIs(DefaultsOf(*built, "Empty"), OwnValue, OwnSpeed));
    }
}

// 에셋 목록은 상태 번호 순이고 같은 에셋은 한 번이다. 자식은 Linked처럼 버린다.
TEST(StateTreeLinkedAssetCompile_Assets) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    PairScene tree;
    REQUIRE(tree.ready);
    const ObjectHandle other = tree.scene.Tree(3);
    const ObjectHandle second = tree.CallAsset(tree.root, "Second", other);
    REQUIRE(!second.IsNull() && !tree.Child(second, "Ignored").IsNull());
    REQUIRE(!tree.CallAsset(tree.root, "Third", tree.asset).IsNull());
    const SharedPtr<const StateTreeTemplate> built = tree.BuildOf(tree.host);
    REQUIRE(built.Get() != nullptr && built->States().Size() == 4);
    REQUIRE(built->LinkedAssets().Size() == 2);
    CHECK(built->LinkedAssets()[0] == tree.asset && built->LinkedAssets()[1] == other);
    CHECK(!built->States()[0].linkedAssetIndex.IsValid());
    CHECK(built->States()[1].linkedAssetIndex.value == 0);
    CHECK(built->States()[2].linkedAssetIndex.value == 1);
    CHECK(built->States()[3].linkedAssetIndex.value == 0);
    CHECK(built->MaxActiveFrames() == StateTreeMaxActiveFrames);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::LinkedChildrenTemplate) == 1);
    CHECK(logs.CountContaining(LogLevel::Warning, "") == 1);

    // 부르는 쪽 없는 에셋은 그대로다.
    const SharedPtr<const StateTreeTemplate> asset = tree.BuildOf(tree.asset);
    REQUIRE(asset.Get() != nullptr);
    CHECK(asset->LinkedAssets().IsEmpty() && asset->MaxActiveFrames() == 1);
}

// 매개변수는 에셋의 전역 매개변수에 override한 것만 얹은 것이다. 옮길 수 없는 값은 Warning 뒤
// 기본값이다.
TEST(StateTreeLinkedAssetCompile_Parameters) {
    enum class Case : uint8 {
        NoValues,
        NoOverride,
        Speed,
        Unknown
    };

    for (const Case item : {Case::NoValues, Case::NoOverride, Case::Speed, Case::Unknown}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        PairScene tree;
        REQUIRE(tree.ready);
        tree.Use(tree.asset);
        REQUIRE(AddGlobalPair(tree, AssetValue, AssetSpeed));
        tree.Use(tree.host);
        if (item != Case::NoValues) {
            REQUIRE(AddPair(tree, tree.call, OwnValue, OwnSpeed) != Guid{});
        }

        if (item == Case::Speed || item == Case::Unknown) {
            const Guid id = item == Case::Speed ? SpeedId : tree.scene.NextId();
            REQUIRE(Override(tree, tree.call, id));
        }

        const AssetTemplates templates(tree);
        REQUIRE(templates.ready);
        const PropertyBag& bag = DefaultsOf(*templates.host, "Call");
        CHECK(PairIs(bag, AssetValue, item == Case::Speed ? OwnSpeed : AssetSpeed));
        CHECK(bag.Layout() == templates.asset->DefaultParameters().Layout());
        const uint32 unknown = item == Case::Unknown ? 1 : 0;
        CHECK(logs.Count(LogLevel::Warning, state_tree_test::ParameterOverrideTemplate) == unknown);
        CHECK(logs.CountContaining(LogLevel::Warning, "linked asset '") == unknown);
        CHECK(logs.CountContaining(LogLevel::Warning, "") == unknown);
    }
}

// 저장했다 읽어도 같은 에셋을 부른다.
TEST(StateTreeLinkedAssetCompile_RoundTrip) {
    PairScene tree;
    REQUIRE(tree.ready);
    tree.Use(tree.asset);
    REQUIRE(AddGlobalPair(tree, AssetValue, AssetSpeed));
    tree.Use(tree.host);
    REQUIRE(AddPair(tree, tree.call, OwnValue, OwnSpeed) != Guid{});
    REQUIRE(Override(tree, tree.call, ValueId));
    asset_test::AssetEnv& env = tree.scene.env;
    constexpr usize Packages = 2;
    Array<uint8> files[Packages] = {
        asset_test::Write(env.allocator, *env.source, tree.scene.packages[0].Handle(),
                          asset_test::EditorOptions()),
        asset_test::Write(env.allocator, *env.source, tree.scene.packages[1].Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty());
    RootRef<Object> roots[Packages];
    ObjectHandle packages[Packages];
    REQUIRE(asset_test::LoadAll(env, *env.target, files, PackageKind::Editor, nullptr, roots,
                                packages));
    ObjectRegistry& target = *env.target;
    auto host = target.FindObject(target.OwnerAccess(), packages[0], StringView());
    auto asset = target.FindObject(target.OwnerAccess(), packages[1], StringView());
    REQUIRE(host && asset);
    auto built = BuildStateTreeTemplate(target, target.OwnerAccess(), host.Value(), env.allocator);
    REQUIRE(built);
    const StateTreeTemplate& templ = *built.Value();
    REQUIRE(templ.LinkedAssets().Size() == 1);
    CHECK(templ.LinkedAssets()[0] == asset.Value());
    CHECK(PairIs(DefaultsOf(templ, "Call"), OwnValue, AssetSpeed));
}

} // namespace state_tree_linked_asset_compile_tests_file

} // namespace rocks::test
