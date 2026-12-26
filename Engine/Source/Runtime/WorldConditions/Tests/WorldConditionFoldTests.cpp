#include "WorldConditionTestSupport.h"

// 조건 식의 괄호 접기다(Docs/Design/SmartObject 2.1·2.5절).
namespace rocks::test {

namespace world_condition_fold_tests_file {

namespace {

using namespace world_condition_fixture;
using world_condition_test::ConditionScene;

// 식의 항 하나다.
struct Term {
    WorldConditionOperator conditionOperator = WorldConditionOperator::And;
    uint8 depth = 0;
    bool value = false;
    bool invert = false;
};

bool Combine(WorldConditionOperator conditionOperator, bool left, bool right) noexcept {
    return conditionOperator == WorldConditionOperator::And ? left && right : left || right;
}

// 항 [begin, end)의 답을 괄호의 뜻대로 직접 계산한다. 가장 얕은 연산 가운데 마지막이 이 묶음의
// 바깥 연산이고(왼쪽부터 묶는다), 그 양쪽은 저마다 한 묶음이다.
bool ReferenceAnswer(const Term* terms, usize begin, usize end) noexcept {
    if (end - begin == 1) {
        return terms[begin].value;
    }

    usize split = begin + 1;
    for (usize index = begin + 2; index < end; ++index) {
        if (terms[index].depth <= terms[split].depth) {
            split = index;
        }
    }

    return Combine(terms[split].conditionOperator, ReferenceAnswer(terms, begin, split),
                   ReferenceAnswer(terms, split, end));
}

// scene의 조건들을 terms로 맞추고 평가한다.
template <usize Count>
bool Evaluate(ConditionScene& scene, const SharedPtr<const WorldConditionContextLayout>& layout,
              TestWorldCondition* (&conditions)[Count], const Term (&terms)[Count]) noexcept {
    for (usize index = 0; index < Count; ++index) {
        conditions[index]->conditionOperator = terms[index].conditionOperator;
        conditions[index]->expressionDepth = terms[index].depth;
        // 항의 답은 뒤집은 뒤의 값이다.
        conditions[index]->invert = terms[index].invert;
        conditions[index]->probe->answer = terms[index].value != conditions[index]->invert;
    }

    auto made = scene.Build(layout);
    WorldConditionState state(scene.counting);
    WorldConditionContext context(scene.registry, scene.access, *layout);
    if (!made || !state.Initialize(Move(made.Value())) || !state.Activate(context)) {
        platform::Fatal("The test expression could not be prepared");
    }

    const bool answer = state.IsTrue(context);
    state.Deactivate(context);
    return answer;
}

} // namespace

TEST(WorldConditionFold_NamedExpressions) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    TestWorldCondition* conditions[] = {scene.Add(), scene.Add(), scene.Add()};
    REQUIRE(conditions[0] != nullptr && conditions[1] != nullptr && conditions[2] != nullptr);
    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    constexpr WorldConditionOperator And = WorldConditionOperator::And;
    constexpr WorldConditionOperator Or = WorldConditionOperator::Or;
    for (uint32 bits = 0; bits < 8; ++bits) {
        const bool a = (bits & 1) != 0;
        const bool b = (bits & 2) != 0;
        const bool c = (bits & 4) != 0;
        // 첫 항의 연산과 깊이는 뜻이 없다.
        CHECK(Evaluate(scene, layout.Value(), conditions, {{Or, 0, a}, {And, 0, b}, {Or, 1, c}}) ==
              (a && (b || c)));
        CHECK(Evaluate(scene, layout.Value(), conditions, {{And, 0, a}, {And, 1, b}, {Or, 0, c}}) ==
              ((a && b) || c));
        CHECK(Evaluate(scene, layout.Value(), conditions, {{And, 3, a}, {Or, 0, b}, {And, 0, c}}) ==
              ((a || b) && c));
        CHECK(Evaluate(scene, layout.Value(), conditions, {{And, 0, a}, {Or, 0, b}, {And, 4, c}}) ==
              (a || (b && c)));
    }
}

// Count개 항의 연산·값·뒤집기·깊이를 모두 섞어 다른 답의 수를 센다. 항마다 3bit(연산·값·뒤집기)다.
template <usize Count>
uint32 CountMismatches(ConditionScene& scene) noexcept {
    constexpr uint32 BitsPerTerm = 3;
    constexpr uint32 DepthCount = WorldConditionMaxDepth + 1;
    TestWorldCondition* conditions[Count] = {};
    for (TestWorldCondition*& condition : conditions) {
        condition = scene.Add();
        if (condition == nullptr) {
            platform::Fatal("The test condition could not be made");
        }
    }

    auto layout = scene.MakeLayout();
    if (!layout) {
        platform::Fatal("The test layout could not be made");
    }

    uint32 depthShapes = 1;
    for (usize index = 1; index < Count; ++index) {
        depthShapes *= DepthCount;
    }

    uint32 mismatches = 0;
    for (uint32 shape = 0; shape < depthShapes; ++shape) {
        for (uint32 bits = 0; bits < (1u << (BitsPerTerm * Count)); ++bits) {
            Term terms[Count];
            uint32 depths = shape;
            for (usize index = 0; index < Count; ++index) {
                const uint32 own = bits >> (BitsPerTerm * index);
                terms[index].conditionOperator =
                    (own & 1) != 0 ? WorldConditionOperator::Or : WorldConditionOperator::And;
                terms[index].value = (own & 2) != 0;
                terms[index].invert = (own & 4) != 0;
                // 첫 항의 깊이는 뜻이 없다.
                if (index != 0) {
                    terms[index].depth = static_cast<uint8>(depths % DepthCount);
                    depths /= DepthCount;
                }
            }

            if (Evaluate(scene, layout.Value(), conditions, terms) !=
                ReferenceAnswer(terms, 0, Count)) {
                ++mismatches;
            }
        }
    }

    return mismatches;
}

TEST(WorldConditionFold_EveryExpressionUpToThreeTerms) {
    ConditionScene one;
    ConditionScene two;
    ConditionScene three;
    REQUIRE(one.Ready() && two.Ready() && three.Ready());
    CHECK(CountMismatches<1>(one) == 0);
    CHECK(CountMismatches<2>(two) == 0);
    CHECK(CountMismatches<3>(three) == 0);
}

TEST(WorldConditionFold_FiveTermsReachTheDeepestSlot) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    TestWorldCondition* conditions[] = {scene.Add(), scene.Add(), scene.Add(), scene.Add(),
                                        scene.Add()};
    for (TestWorldCondition* const condition : conditions) {
        REQUIRE(condition != nullptr);
    }

    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    constexpr uint8 Shapes[][5] = {
        {0, 1, 2, 3, 4}, {0, 4, 3, 2, 1}, {0, 4, 0, 4, 0}, {0, 2, 4, 1, 3}, {0, 4, 4, 4, 4}};
    uint32 mismatches = 0;
    for (const auto& shape : Shapes) {
        for (uint32 bits = 0; bits < 512; ++bits) {
            Term terms[5];
            for (uint32 index = 0; index < 5; ++index) {
                terms[index].depth = shape[index];
                terms[index].value = (bits >> index & 1) != 0;
                terms[index].conditionOperator = index != 0 && (bits >> (4 + index) & 1) != 0
                                                     ? WorldConditionOperator::Or
                                                     : WorldConditionOperator::And;
            }

            if (Evaluate(scene, layout.Value(), conditions, terms) !=
                ReferenceAnswer(terms, 0, 5)) {
                ++mismatches;
            }
        }
    }

    CHECK(mismatches == 0);
}

} // namespace world_condition_fold_tests_file

} // namespace rocks::test
