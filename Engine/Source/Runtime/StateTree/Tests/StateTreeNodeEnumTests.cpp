#include "StateTreeCompileMessages.h"
#include "StateTreeNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Conditions/StateTreeCompareEnumCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareEnumCondition.h>
#include <StateTree/Considerations/StateTreeEnumInputConsideration.generated.h>
#include <StateTree/Considerations/StateTreeEnumInputConsideration.h>
#include <StateTreeTestFixtures/TestContextEnum.generated.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestWideEnum.generated.h>
#include <StateTreeTestFixtures/TestWideEnum.h>

// enum condition과 consideration의 시험이다(Docs/Design/StateTree 11.9절, SR5b).
namespace rocks::test {

namespace state_tree_node_enum_tests_file {

namespace {

using namespace state_tree_node_test;
using state_tree_fixture::TestContextEnum;
using state_tree_fixture::TestWideEnum;
using Compare = StateTreeCompareEnumCondition;
using Scores = StateTreeEnumInputConsideration;

constexpr const char* MixedError =
    "State Tree ({Asset}) node ({Node}) mixes two enums ({First}) and ({Second})";
constexpr const char* UnknownEnumError =
    "State Tree ({Asset}) node ({Node}) enum ({Id}) is not a registered enum";
constexpr const char* TwiceError =
    "State Tree ({Asset}) node ({Node}) scores enum value {Value} twice";
constexpr Guid UnknownEnum{0x5352356265000000ull, 1};
constexpr uint64 PackageTreeId = 5;

// 다른 enum인데 수는 TestContextEnum::Second와 같다.
StateTreeAnyEnum SameNumberOfOtherEnum() noexcept {
    StateTreeAnyEnum value;
    value.enumType = GeneratedType<TestWideEnum>::Id();
    value.value = static_cast<int64>(TestContextEnum::Second);
    return value;
}

bool AddScore(Scores& node, int64 value, float score) noexcept {
    StateTreeEnumValueScorePair pair;
    pair.value = value;
    pair.score = score;
    return node.enumValueScorePairs.pairs.TryPushBack(pair).IsOk();
}

// configure가 채운 노드의 컴파일이 error 하나와 함께 실패하는지다.
template <class Fn>
bool CompareFails(const char* error, Fn&& configure) noexcept {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ConditionTree<Compare> tree(configure);
    return tree.ready && tree.Build().Get() == nullptr && logs.Count(LogLevel::Error, error) == 1 &&
           logs.Count(LogLevel::Error, state_tree_test::CantCreateTemplate) == 1;
}

template <class Fn>
bool ScoresFail(const char* error, Fn&& configure) noexcept {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ScoreTree<Scores> tree(0.0f, true);
    if (!tree.ready) {
        return false;
    }

    configure(tree.Input());
    return tree.Build().Get() == nullptr && logs.Count(LogLevel::Error, error) == 1 &&
           logs.Count(LogLevel::Error, state_tree_test::CantCreateTemplate) == 1;
}

} // namespace

TEST(StateTreeNodeCondition_CompareEnum) {
    constexpr TestContextEnum Values[] = {TestContextEnum::First, TestContextEnum::Second};
    for (const TestContextEnum left : Values) {
        for (const TestContextEnum right : Values) {
            for (const bool invert : {false, true}) {
                ConditionTree<Compare> tree([&](Compare& node) noexcept {
                    node.instance.left = StateTreeAnyEnum::Of(left);
                    node.instance.right = StateTreeAnyEnum::Of(right);
                    node.invert = invert;
                });
                REQUIRE(tree.Feed());
                CHECK(tree.Ask() == AnswerOf((left == right) != invert));
            }
        }
    }
}

// 실행 중에 온 다른 enum의 값은 수가 같아도 다르다.
TEST(StateTreeNodeCondition_CompareEnumOtherAtRuntime) {
    ConditionTree<Compare> tree([](Compare& node) noexcept {
        node.instance.left = StateTreeAnyEnum::Of(TestContextEnum::Second);
        node.instance.right = StateTreeAnyEnum::Of(TestContextEnum::Second);
    });
    REQUIRE(tree.ready &&
            FeedInput<StateTreeCompareEnumConditionInstanceData>(
                tree, tree.Get<Compare>(tree.node)->id, "left", SameNumberOfOtherEnum()));
    CHECK(tree.Ask() == Answer::False);
}

TEST(StateTreeNodeCondition_CompareEnumErrors) {
    CHECK(CompareFails(MixedError, [](Compare& node) noexcept {
        node.instance.left = StateTreeAnyEnum::Of(TestContextEnum::First);
        node.instance.right = StateTreeAnyEnum::Of(TestWideEnum::Low);
    }));
    CHECK(CompareFails(MixedError, [](Compare& node) noexcept {
        node.instance.left = StateTreeAnyEnum::Of(TestContextEnum::First);
    }));
    CHECK(CompareFails(UnknownEnumError, [](Compare&) noexcept {}));
    CHECK(CompareFails(UnknownEnumError, [](Compare& node) noexcept {
        node.instance.left.enumType = UnknownEnum;
        node.instance.right.enumType = UnknownEnum;
    }));
}

// 같은 값의 점수다. 없으면 0이다. 음수와 32 bit를 넘는 값도 구별한다.
TEST(StateTreeNodeConsideration_EnumInput) {
    const auto scored = [](float expected, TestWideEnum input, bool withHigh) noexcept {
        return ScoreIs<Scores>(expected, [&](Scores& node) noexcept {
            node.instance.input = StateTreeAnyEnum::Of(input);
            node.enumValueScorePairs.enumType = GeneratedType<TestWideEnum>::Id();
            CHECK(AddScore(node, static_cast<int64>(TestWideEnum::Low), 0.25f));
            if (withHigh) {
                CHECK(AddScore(node, static_cast<int64>(TestWideEnum::High), 0.75f));
            }
        });
    };
    CHECK(scored(0.25f, TestWideEnum::Low, true));
    CHECK(scored(0.75f, TestWideEnum::High, true));
    CHECK(scored(0.0f, TestWideEnum::High, false));
}

// 실행 중에 온 다른 enum의 값은 수가 같아도 0점이다(SRD102).
TEST(StateTreeNodeConsideration_EnumInputOtherAtRuntime) {
    ScoreTree<Scores> tree(0.5f, true);
    REQUIRE(tree.ready);
    Scores& node = tree.Input();
    node.instance.input.enumType = GeneratedType<TestContextEnum>::Id();
    node.enumValueScorePairs.enumType = GeneratedType<TestContextEnum>::Id();
    REQUIRE(AddScore(node, static_cast<int64>(TestContextEnum::Second), 1.0f));
    REQUIRE(FeedInput<StateTreeEnumInputConsiderationInstanceData>(tree, node.id, "input",
                                                                   SameNumberOfOtherEnum()));
    CHECK(Starts(tree.Build(), tree.scene.env.allocator, "Root.Y"));
}

TEST(StateTreeNodeConsideration_EnumInputErrors) {
    CHECK(ScoresFail(MixedError, [](Scores& node) noexcept {
        node.instance.input = StateTreeAnyEnum::Of(TestContextEnum::First);
        node.enumValueScorePairs.enumType = GeneratedType<TestWideEnum>::Id();
    }));
    CHECK(ScoresFail(UnknownEnumError, [](Scores&) noexcept {}));
    CHECK(ScoresFail(TwiceError, [](Scores& node) noexcept {
        node.instance.input = StateTreeAnyEnum::Of(TestWideEnum::Low);
        node.enumValueScorePairs.enumType = GeneratedType<TestWideEnum>::Id();
        CHECK(AddScore(node, 3, 0.5f) && AddScore(node, 4, 0.5f) && AddScore(node, 3, 0.25f));
    }));
}

TEST(StateTreeNodeConsideration_EnumPackageRoundTrip) {
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(PackageTreeId);
    const ObjectHandle state = scene.State(tree, "Root");
    const ObjectHandle node = scene.Node<Scores>(tree, "N");
    REQUIRE(scene.AddRoot(tree, state) && scene.Add(state, &StateTreeState::considerations, node));
    Scores* const source = scene.Get<Scores>(node);
    source->instance.input = StateTreeAnyEnum::Of(TestWideEnum::Low);
    source->enumValueScorePairs.enumType = GeneratedType<TestWideEnum>::Id();
    REQUIRE(AddScore(*source, static_cast<int64>(TestWideEnum::High), 0.5f));
    RootRef<Object> root;
    const StateTreeState* const loadedState = ReloadRootState(scene, root);
    REQUIRE(loadedState != nullptr && loadedState->considerations.Size() == 1);
    const Scores* const loaded =
        asset_test::Pointer<Scores>(*scene.env.target, loadedState->considerations[0]);
    REQUIRE(loaded != nullptr && loaded->enumValueScorePairs.pairs.Size() == 1);
    CHECK(loaded->instance.input == StateTreeAnyEnum::Of(TestWideEnum::Low));
    CHECK(loaded->enumValueScorePairs.enumType == GeneratedType<TestWideEnum>::Id());
    CHECK(loaded->enumValueScorePairs.pairs[0].value == static_cast<int64>(TestWideEnum::High));
    CHECK(loaded->enumValueScorePairs.pairs[0].score == 0.5f);
}

} // namespace state_tree_node_enum_tests_file

} // namespace rocks::test
