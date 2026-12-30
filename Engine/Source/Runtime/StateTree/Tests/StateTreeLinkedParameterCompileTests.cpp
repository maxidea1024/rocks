#include "StateTreeCompileMessages.h"
#include "StateTreeLinkedParameterTestSupport.h"

#include <Base/InitializerList.h>

// 연결 상태의 매개변수 컴파일 시험이다(Docs/Design/StateTree 10.9절, SR4c2a): Subtree의 서술과
// 기본값, parameterOverrides, 맞지 않는 override, 묶을 수 없는 Subtree 매개변수.
namespace rocks::test {

namespace state_tree_linked_parameter_compile_tests_file {

namespace {

using namespace state_tree_linked_test;

constexpr int32 SubValue = 2;
constexpr int32 SubSpeed = 3;
constexpr int32 OwnValue = 10;
constexpr int32 OwnSpeed = 20;

// Root{L → S}다.
struct PairTree : ExecScene {
    PairTree() noexcept : ExecScene(1) {
        root = Root("Root");
        subtree = Subtree(ObjectHandle{}, "S");
        linked = Linked(root, "L", subtree);
        ready = scene.registered && !linked.IsNull();
    }

    ObjectHandle root;
    ObjectHandle subtree;
    ObjectHandle linked;
    bool ready = false;
};

// 상태 name의 매개변수 기본값이다(template 표).
const PropertyBag& DefaultsOf(const StateTreeTemplate& templ, StringView name) noexcept {
    const StateTreeStateHandle state = state_tree_exec_test::StateNamed(templ, name);
    const StateTreeInstanceValue& value =
        templ.InstanceTemplates()[templ.States()[state.index].parameterTemplateIndex.value];
    return static_cast<const StateTreeCompactParameters*>(value.Data())->parameters;
}

// 두 멤버가 value·speed이고 배치가 Subtree S와 같은지다.
bool LinkedIs(const StateTreeTemplate& templ, int64 value, int64 speed) noexcept {
    const PropertyBag& bag = DefaultsOf(templ, "L");
    const auto actual = bag.GetInt64(SpeedName);
    return bag.Layout() == DefaultsOf(templ, "S").Layout() && ValueOf(bag) == value && actual &&
           actual.Value() == speed;
}

} // namespace

// 연결 상태는 Subtree의 서술과 기본값을 쓰고 override한 것만 자기 값이다. override하지 않은 자기
// 값은 쓰지 않는다. 같은 id를 거듭 적어도 된다.
TEST(StateTreeLinkedParameter_CompileOverrides) {
    enum class Case : uint8 {
        NoValues,
        NoOverride,
        Speed,
        Both
    };

    for (const Case item : {Case::NoValues, Case::NoOverride, Case::Speed, Case::Both}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        PairTree tree;
        REQUIRE(tree.ready);
        REQUIRE(AddPair(tree, tree.subtree, SubValue, SubSpeed) != Guid{});
        if (item != Case::NoValues) {
            REQUIRE(AddPair(tree, tree.linked, OwnValue, OwnSpeed) != Guid{});
        }

        if (item == Case::Speed || item == Case::Both) {
            REQUIRE(Override(tree, tree.linked, SpeedId) && Override(tree, tree.linked, SpeedId));
        }

        if (item == Case::Both) {
            REQUIRE(Override(tree, tree.linked, ValueId));
        }

        const SharedPtr<const StateTreeTemplate> built = tree.Build();
        REQUIRE(built.Get() != nullptr);
        CHECK(LinkedIs(*built, item == Case::Both ? OwnValue : SubValue,
                       item == Case::Speed || item == Case::Both ? OwnSpeed : SubSpeed));
        CHECK(ValueOf(DefaultsOf(*built, "S")) == SubValue);
        CHECK(built->States()[0].parameterDataHandle.source ==
              StateTreeDataSourceType::StateParameterData);
        CHECK(built->States()[1].parameterDataHandle.source ==
              StateTreeDataSourceType::StateParameterData);
        CHECK(built->States()[2].parameterDataHandle.source ==
              StateTreeDataSourceType::SubtreeParameterData);
        CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
        // 에셋은 그대로다.
        CHECK(item == Case::NoValues ||
              ValueOf(tree.Get<StateTreeState>(tree.linked)->parameters) == OwnValue);
    }
}

// 수끼리는 바꿔 옮긴다. 옮길 수 없는 종류, 어느 쪽에 없는 id는 한 번씩 Warning 뒤
// 기본값이다(SRD84).
TEST(StateTreeLinkedParameter_CompileMismatch) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    PairTree tree;
    REQUIRE(tree.ready);
    REQUIRE(AddPair(tree, tree.subtree, SubValue, SubSpeed) != Guid{});
    const BagMember members[] = {{"Value", PropertyBagPropertyType::String},
                                 {"Speed", PropertyBagPropertyType::Float64},
                                 {"Extra", PropertyBagPropertyType::Int32}};
    StateTreeState* linked = tree.Get<StateTreeState>(tree.linked);
    REQUIRE(MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members,
                    linked->parameters));
    REQUIRE(linked->parameters.SetString("Value", "text"));
    REQUIRE(linked->parameters.SetFloat64(SpeedName, OwnSpeed));
    linked->parametersId = tree.scene.NextId();
    const Guid unknown = tree.scene.NextId();
    for (const Guid id : {ValueId, SpeedId, BagField(2), unknown, unknown}) {
        REQUIRE(Override(tree, tree.linked, id));
    }

    const SharedPtr<const StateTreeTemplate> built = tree.Build();
    REQUIRE(built.Get() != nullptr);
    CHECK(LinkedIs(*built, SubValue, OwnSpeed));
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::ParameterOverrideTemplate) == 3);
}

// Subtree의 매개변수는 부르는 쪽이 채우므로 묶을 수 없다. 연결 상태의 것은 묶는다.
TEST(StateTreeLinkedParameter_CompileBinding) {
    for (const bool toSubtree : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        PairTree tree;
        REQUIRE(tree.ready);
        const Guid globals = state_tree_parameter_test::AddGlobals(tree, OwnValue);
        const Guid subtree = AddPair(tree, tree.subtree, SubValue, SubSpeed);
        const Guid linked = AddParametersId(tree, tree.linked);
        REQUIRE(globals != Guid{} && subtree != Guid{} && linked != Guid{});
        REQUIRE(FeedParameters(tree, globals, toSubtree ? subtree : linked));
        auto built = tree.scene.Build(tree.tree);
        CHECK((built ? ErrorCode::None : built.Error()) ==
              (toSubtree ? ErrorCode::InvalidArgument : ErrorCode::None));
        CHECK(logs.Count(LogLevel::Error, state_tree_test::SubtreeParametersBoundTemplate) ==
              (toSubtree ? 1u : 0u));
    }
}

// 연결되지 않은 종류의 상태는 parameterOverrides를 보지 않는다.
TEST(StateTreeLinkedParameter_CompileOtherTypes) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    PairTree tree;
    REQUIRE(tree.ready);
    REQUIRE(AddPair(tree, tree.root, OwnValue, OwnSpeed) != Guid{});
    REQUIRE(Override(tree, tree.root, tree.scene.NextId()));
    REQUIRE(Override(tree, tree.subtree, tree.scene.NextId()));
    const SharedPtr<const StateTreeTemplate> built = tree.Build();
    REQUIRE(built.Get() != nullptr);
    CHECK(ValueOf(DefaultsOf(*built, "Root")) == OwnValue);
    CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
}

} // namespace state_tree_linked_parameter_compile_tests_file

} // namespace rocks::test
