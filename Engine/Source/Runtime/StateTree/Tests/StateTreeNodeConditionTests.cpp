#include "StateTreeNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Platform/PlatformMath.h>
#include <StateTree/Conditions/StateTreeCompareBoolCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareBoolCondition.h>
#include <StateTree/Conditions/StateTreeCompareDistanceCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareDistanceCondition.h>
#include <StateTree/Conditions/StateTreeCompareFloatCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareFloatCondition.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.h>
#include <StateTree/Conditions/StateTreeCompareNameCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareNameCondition.h>
#include <StateTree/Conditions/StateTreeRandomCondition.generated.h>
#include <StateTree/Conditions/StateTreeRandomCondition.h>

// 표준 condition의 시험이다(Docs/Design/StateTree 11.3절, SR5a): 연산자마다의 답, 뒤집기, NaN,
// 거리의 경계, 이름 비교, 난수의 경계와 재현, 모르는 연산자의 컴파일 Error.
namespace rocks::test {

namespace state_tree_node_condition_tests_file {

namespace {

using namespace state_tree_node_test;
using Operator = StateTreeComparisonOperator;

constexpr const char* OperatorError =
    "State Tree ({Asset}) node ({Node}) has an unknown comparison operator";
constexpr const char* NodeError = "State Tree ({Asset}) node ({Node}) can't be created: {Error}";
constexpr const char* InputErrorPart = "is expected to have a binding";
// 연산자 목록 밖의 저장된 값이다.
constexpr Operator UnknownOperator = static_cast<Operator>(6);
// 난수보다 조금 큰 문턱을 만드는 간격이다(난수 간격 2^-24보다 크다).
constexpr float ThresholdStep = 1.0f / 1048576.0f;

struct OperatorRow {
    Operator comparison;
    // left가 right보다 작을 때, 같을 때, 클 때의 답이다.
    bool less;
    bool equal;
    bool greater;
};

constexpr OperatorRow OperatorRows[] = {
    {Operator::Less, true, false, false},          {Operator::LessOrEqual, true, true, false},
    {Operator::Equal, false, true, false},         {Operator::NotEqual, true, false, true},
    {Operator::GreaterOrEqual, false, true, true}, {Operator::Greater, false, false, true}};

// left·right를 comparison으로 견준 답이다.
template <class T, class Value>
Answer Compare(Value left, Value right, Operator comparison, bool invert = false) noexcept {
    ConditionTree<T> tree([&](T& node) noexcept {
        node.instance.left = left;
        node.instance.right = right;
        node.comparison = comparison;
        node.invert = invert;
    });
    if (!tree.Feed()) {
        return Answer::Error;
    }

    return tree.Ask();
}

template <class T, class Value>
void CheckOperators() noexcept {
    for (const OperatorRow& row : OperatorRows) {
        for (const bool invert : {false, true}) {
            CHECK(Compare<T>(Value(1), Value(2), row.comparison, invert) ==
                  AnswerOf(row.less != invert));
            CHECK(Compare<T>(Value(2), Value(2), row.comparison, invert) ==
                  AnswerOf(row.equal != invert));
            CHECK(Compare<T>(Value(3), Value(2), row.comparison, invert) ==
                  AnswerOf(row.greater != invert));
        }
    }
}

// (1, 1, 1)에서 (4, 5, 1)까지의 거리 5를 distance와 견준 답이다.
Answer CompareDistance(double distance, Operator comparison, bool invert = false) noexcept {
    ConditionTree<StateTreeCompareDistanceCondition> tree(
        [&](StateTreeCompareDistanceCondition& node) noexcept {
            node.instance.source = Vec3d(1.0, 1.0, 1.0);
            node.instance.target = Vec3d(4.0, 5.0, 1.0);
            node.instance.distance = distance;
            node.comparison = comparison;
            node.invert = invert;
        });
    if (!tree.Feed()) {
        return Answer::Error;
    }

    return tree.Ask();
}

Answer CompareNames(StringView left, StringView right, bool invert = false) noexcept {
    ConditionTree<StateTreeCompareNameCondition> tree(
        [](StateTreeCompareNameCondition&) noexcept {});
    auto* const node = tree.Get<StateTreeCompareNameCondition>(tree.node);
    if (node == nullptr) {
        return Answer::Error;
    }

    node->instance.left = tree.scene.N(left);
    node->instance.right = tree.scene.N(right);
    node->invert = invert;
    if (!tree.Feed()) {
        return Answer::Error;
    }

    return tree.Ask();
}

// 문턱 threshold로 seed에서 처음 뽑은 답이다.
Answer Draw(float threshold, uint64 seed) noexcept {
    ConditionTree<StateTreeRandomCondition> tree(
        [&](StateTreeRandomCondition& node) noexcept { node.instance.threshold = threshold; });
    return tree.Ask(seed);
}

template <class T>
void CheckUnknownOperator() noexcept {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ConditionTree<T> tree([](T& node) noexcept { node.comparison = UnknownOperator; });
    REQUIRE(tree.ready);
    CHECK(tree.Build().Get() == nullptr);
    CHECK(logs.Count(LogLevel::Error, OperatorError) == 1);
    CHECK(logs.Count(LogLevel::Error, NodeError) == 1);
}

// 입력을 묶지 않으면 컴파일이 실패한다(UE Category="Input").
template <class T>
void CheckUnboundInput() noexcept {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ConditionTree<T> tree([](T&) noexcept {});
    REQUIRE(tree.ready);
    CHECK(tree.Build().Get() == nullptr);
    CHECK(logs.CountContaining(LogLevel::Error, InputErrorPart) == 1);
}

} // namespace

TEST(StateTreeNodeCondition_CompareInt) {
    CheckOperators<StateTreeCompareIntCondition, int32>();
}

// NaN은 NotEqual만 참이다. 허용 오차가 없다.
TEST(StateTreeNodeCondition_CompareFloat) {
    using Node = StateTreeCompareFloatCondition;
    CheckOperators<Node, double>();
    const double notANumber = platform::PlatformMath::QuietNaN<double>();
    for (const OperatorRow& row : OperatorRows) {
        CHECK(Compare<Node>(notANumber, 1.0, row.comparison) ==
              AnswerOf(row.comparison == Operator::NotEqual));
        CHECK(Compare<Node>(notANumber, notANumber, row.comparison) ==
              AnswerOf(row.comparison == Operator::NotEqual));
    }

    CHECK(Compare<Node>(0.1 + 0.2, 0.3, Operator::Equal) == Answer::False);
    CHECK(Compare<Node>(0.0, -0.0, Operator::Equal) == Answer::True);
}

TEST(StateTreeNodeCondition_CompareBool) {
    for (const bool left : {false, true}) {
        for (const bool right : {false, true}) {
            for (const bool invert : {false, true}) {
                ConditionTree<StateTreeCompareBoolCondition> tree(
                    [&](StateTreeCompareBoolCondition& node) noexcept {
                        node.instance.left = left;
                        node.instance.right = right;
                        node.invert = invert;
                    });
                REQUIRE(tree.Feed());
                CHECK(tree.Ask() == AnswerOf((left == right) != invert));
            }
        }
    }
}

// ASCII 대소문자는 가리지 않고 번호는 가린다. 빈 이름끼리는 같다.
TEST(StateTreeNodeCondition_CompareName) {
    CHECK(CompareNames("Bow", "Bow") == Answer::True);
    CHECK(CompareNames("Bow", "bOW") == Answer::True);
    CHECK(CompareNames("Bow", "Sword") == Answer::False);
    CHECK(CompareNames("Bow_1", "Bow_2") == Answer::False);
    CHECK(CompareNames("Bow", "Bow", true) == Answer::False);
    CHECK(CompareNames("Bow", "Sword", true) == Answer::True);
    CHECK(CompareNames("", "") == Answer::True);
}

// 거리와 distance를 제곱끼리 견준다. 음수 distance는 양수와 같다.
TEST(StateTreeNodeCondition_CompareDistance) {
    for (const OperatorRow& row : OperatorRows) {
        for (const bool invert : {false, true}) {
            CHECK(CompareDistance(6.0, row.comparison, invert) == AnswerOf(row.less != invert));
            CHECK(CompareDistance(5.0, row.comparison, invert) == AnswerOf(row.equal != invert));
            CHECK(CompareDistance(-5.0, row.comparison, invert) == AnswerOf(row.equal != invert));
            CHECK(CompareDistance(4.0, row.comparison, invert) == AnswerOf(row.greater != invert));
        }
    }
}

// 이 실행의 난수에서 뽑는다. 뽑은 수가 문턱보다 작을 때만 참이고 같은 seed는 같은 답이다.
TEST(StateTreeNodeCondition_Random) {
    for (const uint64 seed : {1ull, 2ull, 3ull, 77ull}) {
        const float drawn = RandomStream(seed).NextFloat01();
        CHECK(Draw(drawn, seed) == Answer::False);
        CHECK(Draw(drawn + ThresholdStep, seed) == Answer::True);
        CHECK(Draw(drawn + ThresholdStep, seed) == Answer::True);
        CHECK(Draw(0.0f, seed) == Answer::False);
        CHECK(Draw(-1.0f, seed) == Answer::False);
        CHECK(Draw(1.0f, seed) == Answer::True);
    }
}

// 평가할 때마다 새로 뽑는다: A와 B가 차례로 뽑아 처음 참인 쪽에, 둘 다 거짓이면 C에 들어간다.
TEST(StateTreeNodeCondition_RandomDrawsEachTime) {
    constexpr float Half = 0.5f;
    uint32 reached[3]{};
    for (uint64 seed = 1; seed <= 32; ++seed) {
        ConditionTree<StateTreeRandomCondition> tree(
            [](StateTreeRandomCondition& node) noexcept { node.instance.threshold = Half; });
        const ObjectHandle second = tree.scene.Node<StateTreeRandomCondition>(tree.tree, "N2");
        tree.Get<StateTreeRandomCondition>(second)->instance.threshold = Half;
        const ObjectHandle c = tree.Child(tree.root, "C");
        REQUIRE(tree.ready && tree.scene.AddEnterCondition(tree.b, second) &&
                !tree.Task(c, "CT").IsNull());
        RandomStream expected(seed);
        const uint32 index = expected.NextFloat01() < Half   ? 0
                             : expected.NextFloat01() < Half ? 1
                                                             : 2;
        ++reached[index];
        ExecRun run(tree.Build(), tree.scene.env.allocator);
        REQUIRE(run.ready);
        StateTreeStartParameters parameters;
        parameters.randomSeed = seed;
        REQUIRE(run.context.Start(parameters) == StateTreeRunStatus::Running);
        constexpr StringView Paths[] = {"Root.A", "Root.B", "Root.C"};
        CHECK(run.ActiveIs(Paths[index]));
    }

    CHECK(reached[0] != 0 && reached[1] != 0 && reached[2] != 0);
}

TEST(StateTreeNodeCondition_InputMustBeBound) {
    CheckUnboundInput<StateTreeCompareIntCondition>();
    CheckUnboundInput<StateTreeCompareFloatCondition>();
    CheckUnboundInput<StateTreeCompareBoolCondition>();
    CheckUnboundInput<StateTreeCompareNameCondition>();
    CheckUnboundInput<StateTreeCompareDistanceCondition>();
}

// 저장된 연산자가 목록에 없으면 컴파일이 실패한다.
TEST(StateTreeNodeCondition_UnknownOperator) {
    CheckUnknownOperator<StateTreeCompareIntCondition>();
    CheckUnknownOperator<StateTreeCompareFloatCondition>();
    CheckUnknownOperator<StateTreeCompareDistanceCondition>();
}

} // namespace state_tree_node_condition_tests_file

} // namespace rocks::test
