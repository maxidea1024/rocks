#include "ExchangeRigListTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

// 가까움으로 섞는 UE 노드를 옮긴 결과의 시험이다(Docs/Design/UnrealExchange 28.10절).
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_interpolation_tests_file {

namespace {

// 목표가 둘인 노드 하나의 설정이다. 가중은 UE의 식(RBFInterpolator.h)을 따로 셈한 것이다.
struct Case {
    StringView distance;
    StringView kernel;
    StringView radius;
    StringView input;
    StringView first;
    StringView second;
    double weights[2];
    bool isNormalized = false;
};

// 노드가 섞는 값의 타입이다. 값은 두 목표에서 1과 5이고, 회전이면 X축 둘레의 20도와 100도다.
struct Mixed {
    StringView name;
    StringView first;
    StringView second;
    StringView output;
};

constexpr Mixed Kinds[] = {
    {"Float", "1.0", "5.0", ""},
    {"Vector", R"({"X": 1.0, "Y": 0.0, "Z": 0.0})", R"({"X": 5.0, "Y": 0.0, "Z": 0.0})", ".X"},
    {"Color", R"({"R": 1.0, "G": 0.0, "B": 0.0, "A": 1.0})",
     R"({"R": 5.0, "G": 0.0, "B": 0.0, "A": 1.0})", ".R"},
    {"Xform",
     R"({"Rotation": {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0},
         "Translation": {"X": 1.0, "Y": 0.0, "Z": 0.0}, "Scale3D": {"X": 1.0, "Y": 1.0, "Z": 1.0}})",
     R"({"Rotation": {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0},
         "Translation": {"X": 5.0, "Y": 0.0, "Z": 0.0}, "Scale3D": {"X": 1.0, "Y": 1.0, "Z": 1.0}})",
     ".Translation.X"},
    {"Quat", R"({"X": 0.17364817766693033, "Y": 0.0, "Z": 0.0, "W": 0.984807753012208})",
     R"({"X": 0.766044443118978, "Y": 0.0, "Z": 0.0, "W": 0.6427876096865394})", ".X"},
};

// 한 축 둘레의 회전들을 가중해 섞은 각은 각의 방향들을 가중해 더한 방향이다(ControlRig 14.4절).
// 남는 몫은 항등이다.
double MixedTurn(const Case& given) noexcept {
    const double first = math::DegreesToRadians(20.0);
    const double second = math::DegreesToRadians(100.0);
    const double* const weights = given.weights;
    const double rest = given.isNormalized ? 0.0 : math::Max(1.0 - weights[0] - weights[1], 0.0);
    const double angle =
        math::Atan2(weights[0] * math::Sin(first) + weights[1] * math::Sin(second),
                    weights[0] * math::Cos(first) + weights[1] * math::Cos(second) + rest);
    return math::Sin(angle * 0.5);
}

// 받는 값이 source("Quat"나 "Vector")인 노드 다섯이 given의 가중으로 섞는지다.
bool MixesEveryKind(StringView source, const Case& given) noexcept {
    const bool isTurn = source == "Quat";
    RigListScene scene;
    if (!scene.ready) {
        return false;
    }

    scene.text.Event();
    for (const Mixed& kind : Kinds) {
        StringBuilder<> type(scene.allocator);
        StringBuilder<> targets(scene.allocator);
        StringBuilder<> output(scene.allocator);
        if (!type.TryAppendFormat("RigVMFunction_MathRBFInterpolate{}{}", source, kind.name) ||
            !targets.TryAppendFormat(
                R"([{{"Target": {}, "Value": {}}}, {{"Target": {}, "Value": {}}}])", given.first,
                kind.first, given.second, kind.second) ||
            !output.TryAppendFormat("{}.Output{}", kind.name, kind.output)) {
            return false;
        }

        scene.Place(
            kind.name, type.View(),
            {{"Input", given.input},
             {"DistanceFunction", given.distance},
             {"SmoothingFunction", given.kernel},
             {isTurn ? StringView("SmoothingAngle") : StringView("SmoothingRadius"), given.radius},
             {"bNormalizeOutput", given.isNormalized ? StringView("true") : StringView("false")},
             {"Targets", targets.View()}});
        scene.text.Log(output.View());
    }

    const double mixed = given.weights[0] + 5.0 * given.weights[1];
    // 색의 성분은 float이다. 회전을 섞는 노드는 UE와 다르다고 알린다.
    return scene.BeginLoosely() &&
           scene.Logs(mixed, mixed, static_cast<float>(mixed), mixed, MixedTurn(given));
}

} // namespace

TEST(UnrealExchangeRigInterpolation_Vectors) {
    constexpr StringView Origin = R"({"X": 0.0, "Y": 0.0, "Z": 0.0})";
    constexpr StringView Ahead = R"({"X": 10.0, "Y": 0.0, "Z": 0.0})";
    // 두 목표를 잇는 줄의 옆이다.
    constexpr StringView Aside = R"({"X": 2.5, "Y": 1.0, "Z": 0.0})";
    constexpr StringView AxisX = R"({"X": 1.0, "Y": 0.0, "Z": 0.0})";
    constexpr StringView AxisY = R"({"X": 0.0, "Y": 1.0, "Z": 0.0})";
    // X축에서 Y축으로 30도다.
    constexpr StringView Between = R"({"X": 0.8660254037844386, "Y": 0.5, "Z": 0.0})";
    const Case cases[] = {
        // UE의 Gaussian은 exp(-거리 / 반지름²)이다.
        {R"("Euclidean")",
         R"("Gaussian")",
         "3.0",
         Aside,
         Origin,
         Ahead,
         {0.67226565945961314, 0.21009979276963053}},
        {R"("Manhattan")",
         R"("Linear")",
         "20.0",
         Aside,
         Origin,
         Ahead,
         {0.71666666666666667, 0.21666666666666665}},
        {R"("Euclidean")",
         R"("Exponential")",
         "5.0",
         Aside,
         Origin,
         Ahead,
         {0.88940159975670074, 0.1105984002432992},
         true},
        // 방향의 반지름은 라디안이다.
        {R"("ArcLength")",
         R"("Gaussian")",
         "2.0",
         Between,
         AxisX,
         AxisY,
         {0.65728392924347989, 0.32584633173596395}},
        {R"("ArcLength")",
         R"("Cubic")",
         "2.0",
         Between,
         AxisX,
         AxisY,
         {0.736187303738432, 0.47692804447917247}},
    };
    for (const Case& each : cases) {
        CHECK(MixesEveryKind("Vector", each));
    }
}

// 각의 반지름은 도다.
TEST(UnrealExchangeRigInterpolation_Rotations) {
    constexpr StringView Identity = R"({"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0})";
    // X축과 Y축 둘레의 90도와 30도다.
    constexpr StringView Quarter =
        R"({"X": 0.7071067811865476, "Y": 0.0, "Z": 0.0, "W": 0.7071067811865476})";
    constexpr StringView Third =
        R"({"X": 0.25881904510252074, "Y": 0.0, "Z": 0.0, "W": 0.9659258262890683})";
    constexpr StringView SwungQuarter =
        R"({"X": 0.0, "Y": 0.7071067811865476, "Z": 0.0, "W": 0.7071067811865476})";
    constexpr StringView SwungThird =
        R"({"X": 0.0, "Y": 0.25881904510252074, "Z": 0.0, "W": 0.9659258262890683})";
    const Case cases[] = {
        {R"("ArcLength")",
         R"("Gaussian")",
         "45.0",
         Third,
         Identity,
         Quarter,
         {0.41612359947623506, 0.15050661029774182}},
        {R"("ArcLength")",
         R"("Linear")",
         "120.0",
         Third,
         Identity,
         Quarter,
         {0.66666666666666663, 0.33333333333333343}},
        {R"("Euclidean")",
         R"("Exponential")",
         "60.0",
         Third,
         Identity,
         Quarter,
         {0.69261835434081664, 0.3073816456591833},
         true},
        {R"("TwistAngle")",
         R"("Quintic")",
         "100.0",
         Third,
         Identity,
         Quarter,
         {0.74480636282176438, 0.61723434636085917}},
        // 같은 평면에서 돌면 두 엔진의 각이 같다.
        {R"("SwingAngle")",
         R"("Cubic")",
         "120.0",
         SwungThird,
         Identity,
         SwungQuarter,
         {0.71873854052071862, 0.45947928126145965}},
    };
    for (const Case& each : cases) {
        CHECK(MixesEveryKind("Quat", each));
    }
}

// 남는 몫의 색은 검정이 아니라 투명이다.
TEST(UnrealExchangeRigInterpolation_RestIsTransparent) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    // 목표에서 반지름의 반만큼 떨어져 있다.
    scene.Place("Mix", "RigVMFunction_MathRBFInterpolateVectorColor",
                {{"Input", R"({"X": 5.0, "Y": 0.0, "Z": 0.0})"},
                 {"SmoothingFunction", R"("Linear")"},
                 {"SmoothingRadius", "10.0"},
                 {"Targets", R"([{"Target": {"X": 0.0, "Y": 0.0, "Z": 0.0},
                                  "Value": {"R": 4.0, "G": 0.0, "B": 0.0, "A": 1.0}},
                                 {"Target": {"X": -100.0, "Y": 0.0, "Z": 0.0},
                                  "Value": {"R": 8.0, "G": 0.0, "B": 0.0, "A": 1.0}}])"}});
    scene.text.Log("Mix.Output.R");
    scene.text.Log("Mix.Output.A");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(2.0f, 0.5f));
}

TEST(UnrealExchangeRigInterpolation_WarnsAboutSwing) {
    for (const bool isSwing : {false, true}) {
        RigListScene scene;
        REQUIRE(scene.ready);
        scene.text.Event();
        scene.Place("Mix", "RigVMFunction_MathRBFInterpolateQuatFloat",
                    {{"DistanceFunction",
                      isSwing ? StringView(R"("SwingAngle")") : StringView(R"("TwistAngle")")},
                     {"Targets", R"([{"Target": {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0},
                                      "Value": 1.0}])"}});
        scene.text.Log("Mix.Output");
        REQUIRE(scene.BeginLoosely());
        CHECK(scene.attempt->Warned("Mix", ExchangeControlRigRow::Graphs) == isSwing);
        CHECK(scene.attempt->Clean() == !isSwing);
    }
}

// 목표의 한도를 넘는 노드는 실행할 때마다 실패하므로 옮기지 않는다.
TEST(UnrealExchangeRigInterpolation_LimitsTargets) {
    constexpr usize MaxTargets = 64;
    for (const usize count : {MaxTargets, MaxTargets + 1}) {
        RigListScene scene;
        REQUIRE(scene.ready);
        StringBuilder<> targets(scene.allocator);
        REQUIRE(targets.TryAppend("["));
        for (usize index = 0; index < count; ++index) {
            REQUIRE(targets.TryAppendFormat(
                R"({}{{"Target": {{"X": {}.0, "Y": 0.0, "Z": 0.0}}, "Value": 1.0}})",
                index == 0 ? "" : ",", index * 10));
        }

        REQUIRE(targets.TryAppend("]"));
        scene.text.Event();
        scene.Place("Mix", "RigVMFunction_MathRBFInterpolateVectorFloat",
                    {{"Targets", targets.View()}});
        scene.text.Log("Mix.Output");
        if (count <= MaxTargets) {
            REQUIRE(scene.Begin());
            // 첫 목표 위에 있다.
            CHECK(scene.Logs(1.0));
        } else {
            CHECK(scene.Import(scene.types.View()));
            CHECK(scene.Lost("Mix", ExchangeRigNodeProblem::NoMatch) && scene.DisabledCount() == 1);
        }
    }
}

} // namespace exchange_rig_interpolation_tests_file
