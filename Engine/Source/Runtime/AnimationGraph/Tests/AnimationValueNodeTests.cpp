#include "AnimationGraphTestScene.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Text/StringBuilder.h>

// 값 노드의 계산이다(Docs/Design/AnimationGraph 13.4절). 기대값은 손으로 구했다.
namespace animation_value_node_tests {

using namespace animation_graph_test;

constexpr int32 Lowest = NumericLimits<int32>::Min();
constexpr int32 Highest = NumericLimits<int32>::Max();

Slot F(float x, float y = 0.0f, float z = 0.0f) noexcept {
    return Slot::FromFloat(x, y, z);
}

Slot I(int32 value) noexcept {
    return Slot::FromInt(value);
}

Slot B(bool value) noexcept {
    return Slot::FromBool(value);
}

TEST(AnimationValueNodes_FloatArithmetic) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(env.Float("Animation.Add.Float", {F(1.5f), F(2.25f)}) == 3.75f);
    CHECK(env.Float("Animation.Subtract.Float", {F(1.5f), F(2.25f)}) == -0.75f);
    CHECK(env.Float("Animation.Multiply.Float", {F(1.5f), F(-2.0f)}) == -3.0f);
    CHECK(env.Float("Animation.Divide.Float", {F(3.0f), F(-2.0f)}) == -1.5f);
    CHECK(env.Float("Animation.Min.Float", {F(3.0f), F(-2.0f)}) == -2.0f);
    CHECK(env.Float("Animation.Max.Float", {F(3.0f), F(-2.0f)}) == 3.0f);
    CHECK(env.Float("Animation.Abs.Float", {F(-2.5f)}) == 2.5f);
}

TEST(AnimationValueNodes_IntArithmeticWraps) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(env.Int("Animation.Add.Int", {I(7), I(-9)}) == -2);
    CHECK(env.Int("Animation.Add.Int", {I(Highest), I(1)}) == Lowest);
    CHECK(env.Int("Animation.Subtract.Int", {I(Lowest), I(1)}) == Highest);
    CHECK(env.Int("Animation.Multiply.Int", {I(65536), I(65536)}) == 0);
    CHECK(env.Int("Animation.Multiply.Int", {I(-3), I(5)}) == -15);
    // 몫은 0쪽으로 자른다.
    CHECK(env.Int("Animation.Divide.Int", {I(-7), I(2)}) == -3);
    CHECK(env.Int("Animation.Divide.Int", {I(7), I(-1)}) == -7);
    CHECK(env.Int("Animation.Divide.Int", {I(Lowest), I(-1)}) == Lowest);
    CHECK(env.Int("Animation.Min.Int", {I(3), I(-2)}) == -2);
    CHECK(env.Int("Animation.Max.Int", {I(3), I(-2)}) == 3);
    CHECK(env.Int("Animation.Abs.Int", {I(-3)}) == 3);
    CHECK(env.Int("Animation.Abs.Int", {I(Lowest)}) == Lowest);
}

TEST(AnimationValueNodes_DivideByZeroGivesZeroAndReports) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const auto number = env.Evaluate("Animation.Divide.Float", {F(3.0f), F(0.0f)});
    CHECK(number.invalid && number.values[0] == F(0.0f));
    const auto negativeZero = env.Evaluate("Animation.Divide.Float", {F(3.0f), F(-0.0f)});
    CHECK(negativeZero.invalid && negativeZero.values[0] == F(0.0f));
    const auto integer = env.Evaluate("Animation.Divide.Int", {I(3), I(0)});
    CHECK(integer.invalid && integer.values[0] == I(0));

    // 성분 하나만 0이어도 결과 전체가 0이다.
    const auto flat = env.Evaluate("Animation.Divide.Vec2", {F(4.0f, 6.0f), F(2.0f, 0.0f)});
    CHECK(flat.invalid && flat.values[0] == Slot());
    const auto solid =
        env.Evaluate("Animation.Divide.Vec3", {F(4.0f, 6.0f, 8.0f), F(2.0f, 3.0f, 0.0f)});
    CHECK(solid.invalid && solid.values[0] == Slot());
    const auto good =
        env.Evaluate("Animation.Divide.Vec3", {F(4.0f, 6.0f, 8.0f), F(2.0f, 3.0f, -4.0f)});
    CHECK(!good.invalid && good.values[0] == F(2.0f, 2.0f, -2.0f));
    // Vec2의 셋째 성분은 0이지만 보지 않는다.
    const auto pair = env.Evaluate("Animation.Divide.Vec2", {F(4.0f, 6.0f), F(2.0f, 3.0f)});
    CHECK(!pair.invalid && pair.values[0] == F(2.0f, 2.0f));
}

TEST(AnimationValueNodes_VectorArithmetic) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const Slot a = F(1.0f, 2.0f, 3.0f);
    const Slot b = F(4.0f, -5.0f, 6.0f);
    CHECK(env.Evaluate("Animation.Add.Vec3", {a, b}).values[0] == F(5.0f, -3.0f, 9.0f));
    CHECK(env.Evaluate("Animation.Subtract.Vec3", {a, b}).values[0] == F(-3.0f, 7.0f, -3.0f));
    CHECK(env.Evaluate("Animation.Multiply.Vec3", {a, b}).values[0] == F(4.0f, -10.0f, 18.0f));
    CHECK(env.Evaluate("Animation.Scale.Vec3", {a, F(-2.0f)}).values[0] == F(-2.0f, -4.0f, -6.0f));
    CHECK(env.Evaluate("Animation.Add.Vec2", {F(1.0f, 2.0f), F(4.0f, -5.0f)}).values[0] ==
          F(5.0f, -3.0f));
    CHECK(env.Evaluate("Animation.Scale.Vec2", {F(1.0f, 2.0f), F(3.0f)}).values[0] ==
          F(3.0f, 6.0f));
    CHECK(env.Float("Animation.Length.Vec2", {F(3.0f, 4.0f)}) == 5.0f);
    CHECK(env.Float("Animation.Length.Vec3", {F(2.0f, 3.0f, 6.0f)}) == 7.0f);
    // 제곱이 float를 넘는 벡터다.
    CHECK(env.Float("Animation.Length.Vec2", {F(0x3p100f, 0x4p100f)}) == 0x5p100f);
}

TEST(AnimationValueNodes_MakeAndBreak) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(env.Evaluate("Animation.Make.Vec2", {F(1.0f), F(2.0f)}).values[0] == F(1.0f, 2.0f));
    CHECK(env.Evaluate("Animation.Make.Vec3", {F(1.0f), F(2.0f), F(3.0f)}).values[0] ==
          F(1.0f, 2.0f, 3.0f));
    const auto pair = env.Evaluate("Animation.Break.Vec2", {F(1.0f, 2.0f)});
    CHECK(pair.values[0] == F(1.0f) && pair.values[1] == F(2.0f));
    const auto triple = env.Evaluate("Animation.Break.Vec3", {F(1.0f, 2.0f, 3.0f)});
    CHECK(triple.values[0] == F(1.0f) && triple.values[1] == F(2.0f) &&
          triple.values[2] == F(3.0f));
}

TEST(AnimationValueNodes_Clamp) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(env.Float("Animation.Clamp.Float", {F(-1.0f), F(0.0f), F(2.0f)}) == 0.0f);
    CHECK(env.Float("Animation.Clamp.Float", {F(1.5f), F(0.0f), F(2.0f)}) == 1.5f);
    CHECK(env.Float("Animation.Clamp.Float", {F(3.0f), F(0.0f), F(2.0f)}) == 2.0f);
    CHECK(env.Int("Animation.Clamp.Int", {I(9), I(0), I(2)}) == 2);
    // 뒤집힌 범위에서는 최소가 나온다.
    CHECK(env.Float("Animation.Clamp.Float", {F(1.0f), F(5.0f), F(2.0f)}) == 5.0f);
    CHECK(env.Int("Animation.Clamp.Int", {I(7), I(5), I(2)}) == 5);
}

TEST(AnimationValueNodes_RoundingToInteger) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(env.Int("Animation.Truncate", {F(1.75f)}) == 1);
    CHECK(env.Int("Animation.Truncate", {F(-1.75f)}) == -1);
    CHECK(env.Int("Animation.Floor", {F(1.75f)}) == 1);
    CHECK(env.Int("Animation.Floor", {F(-1.25f)}) == -2);
    CHECK(env.Int("Animation.Round", {F(1.5f)}) == 2);
    CHECK(env.Int("Animation.Round", {F(-1.5f)}) == -1);
    CHECK(env.Int("Animation.Round", {F(-1.75f)}) == -2);
    // float로 0.5를 더하면 1이 되는 수다.
    CHECK(env.Int("Animation.Round", {F(0.49999997f)}) == 0);
    for (const StringView key : {StringView("Animation.Truncate"), StringView("Animation.Floor"),
                                 StringView("Animation.Round")}) {
        CHECK(env.Int(key, {F(1.0e20f)}) == Highest);
        CHECK(env.Int(key, {F(-1.0e20f)}) == Lowest);
        CHECK(env.Int(key, {F(2147483648.0f)}) == Highest);
        CHECK(env.Int(key, {F(-2147483648.0f)}) == Lowest);
        CHECK(env.Int(key, {F(2147483520.0f)}) == 2147483520);
    }
}

TEST(AnimationValueNodes_Conversions) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    CHECK(env.Int("Animation.Convert.BoolToInt", {B(true)}) == 1);
    CHECK(env.Int("Animation.Convert.BoolToInt", {B(false)}) == 0);
    CHECK(env.Float("Animation.Convert.BoolToFloat", {B(true)}) == 1.0f);
    CHECK(env.Float("Animation.Convert.BoolToFloat", {B(false)}) == 0.0f);
    CHECK(env.Float("Animation.Convert.IntToFloat", {I(-12)}) == -12.0f);
}

TEST(AnimationValueNodes_CompareNumbers) {
    GraphTestEnv env;
    REQUIRE(env.ready);

    struct Row {
        StringView name;
        bool less;
        bool equal;
        bool greater;
    };

    // (1, 2), (2, 2), (2, 1)의 결과다.
    const Row rows[] = {
        {"Less", true, false, false},    {"LessEqual", true, true, false},
        {"Greater", false, false, true}, {"GreaterEqual", false, true, true},
        {"Equal", false, true, false},   {"NotEqual", true, false, true},
    };
    for (const Row& row : rows) {
        for (const bool integer : {true, false}) {
            StringBuilder<> key(env.allocator);
            REQUIRE(key.TryAppendFormat("Animation.{0}.{1}", row.name,
                                        integer ? StringView("Int") : StringView("Float")));
            const Slot one = integer ? I(1) : F(1.0f);
            const Slot two = integer ? I(2) : F(2.0f);
            CHECK(env.Bool(key.View(), {one, two}) == row.less);
            CHECK(env.Bool(key.View(), {two, two}) == row.equal);
            CHECK(env.Bool(key.View(), {two, one}) == row.greater);
        }
    }

    // 음수와 부호가 다른 0이다.
    CHECK(env.Bool("Animation.Less.Int", {I(Lowest), I(Highest)}));
    CHECK(env.Bool("Animation.Equal.Float", {F(0.0f), F(-0.0f)}));
}

TEST(AnimationValueNodes_NamesIgnoreCase) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    const Slot walk = Slot::FromName(env.Intern("Walk"));
    const Slot upper = Slot::FromName(env.Intern("WALK"));
    const Slot numbered = Slot::FromName(env.Intern("Walk_2"));
    CHECK(env.Bool("Animation.Equal.Name", {walk, upper}));
    CHECK(!env.Bool("Animation.Equal.Name", {walk, numbered}));
    CHECK(!env.Bool("Animation.NotEqual.Name", {walk, upper}));
    CHECK(env.Bool("Animation.NotEqual.Name", {walk, Slot()}));
}

TEST(AnimationValueNodes_BooleanLogicAndSelect) {
    GraphTestEnv env;
    REQUIRE(env.ready);
    for (const bool a : {false, true}) {
        CHECK(env.Bool("Animation.Not", {B(a)}) == !a);
        for (const bool b : {false, true}) {
            CHECK(env.Bool("Animation.And", {B(a), B(b)}) == (a && b));
            CHECK(env.Bool("Animation.Or", {B(a), B(b)}) == (a || b));
            CHECK(env.Bool("Animation.Equal.Bool", {B(a), B(b)}) == (a == b));
            CHECK(env.Bool("Animation.NotEqual.Bool", {B(a), B(b)}) == (a != b));
        }
    }

    const Slot first = F(1.0f, 2.0f, 3.0f);
    const Slot second = F(4.0f, 5.0f, 6.0f);
    for (const StringView type : {StringView("Bool"), StringView("Int"), StringView("Float"),
                                  StringView("Vec2"), StringView("Vec3"), StringView("Name")}) {
        StringBuilder<> key(env.allocator);
        REQUIRE(key.TryAppendFormat("Animation.Select.{0}", type));
        CHECK(env.Evaluate(key.View(), {B(true), first, second}).values[0] == first);
        CHECK(env.Evaluate(key.View(), {B(false), first, second}).values[0] == second);
    }
}

} // namespace animation_value_node_tests
