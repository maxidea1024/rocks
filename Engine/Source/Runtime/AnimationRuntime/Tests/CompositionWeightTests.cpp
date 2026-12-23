#include <AnimationRuntime/Composition/AnimationCompositionLocation.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <Core/Memory/SystemAllocator.h>
#include <Curves/TangentCurve.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

// ACM2a 시험이다(Docs/Design/AnimationComposition 5.4, 11.2절): 블렌드 곡선과 재생 가중.
namespace rocks::test {
namespace composition_weight_tests_file {

constexpr float Tolerance = 1.0e-6f;

struct EasingCase {
    BlendEasing easing;
    // alpha 0.25와 0.75의 값이다(UE 5.8 FAlphaBlend::AlphaToBlendOption의 식으로 구했다).
    float quarter;
    float threeQuarters;
};

constexpr EasingCase EasingCases[] = {
    {BlendEasing::Linear, 0.25f, 0.75f},
    {BlendEasing::Cubic, 0.15625f, 0.84375f},
    {BlendEasing::Hermite, 0.15625f, 0.84375f},
    {BlendEasing::Sinusoidal, 0.1464466f, 0.8535534f},
    {BlendEasing::QuadraticInOut, 0.125f, 0.875f},
    {BlendEasing::CubicInOut, 0.0625f, 0.9375f},
    {BlendEasing::QuarticInOut, 0.03125f, 0.96875f},
    {BlendEasing::QuinticInOut, 0.015625f, 0.984375f},
    {BlendEasing::CircularIn, 0.0317542f, 0.3385622f},
    {BlendEasing::CircularOut, 0.6614378f, 0.9682458f},
    {BlendEasing::CircularInOut, 0.0669873f, 0.9330127f},
    {BlendEasing::ExponentialIn, 0.0055243f, 0.1767767f},
    {BlendEasing::ExponentialOut, 0.8232233f, 0.9944757f},
    {BlendEasing::ExponentialInOut, 0.015625f, 0.984375f},
};

TEST(CompositionWeight_Easing) {
    // Custom을 뺀 모든 곡선이다.
    static_assert(sizeof(EasingCases) / sizeof(EasingCases[0]) == BlendEasingCount - 1);
    for (const EasingCase& entry : EasingCases) {
        CHECK(Near(EvaluateBlendEasing(entry.easing, 0.0f, nullptr), 0.0f, Tolerance));
        CHECK(Near(EvaluateBlendEasing(entry.easing, 0.25f, nullptr), entry.quarter, Tolerance));
        CHECK(Near(EvaluateBlendEasing(entry.easing, 0.75f, nullptr), entry.threeQuarters,
                   Tolerance));
        CHECK(Near(EvaluateBlendEasing(entry.easing, 1.0f, nullptr), 1.0f, Tolerance));
        // 범위 밖은 자른다.
        CHECK(EvaluateBlendEasing(entry.easing, -1.0f, nullptr) ==
              EvaluateBlendEasing(entry.easing, 0.0f, nullptr));
        CHECK(EvaluateBlendEasing(entry.easing, 2.0f, nullptr) ==
              EvaluateBlendEasing(entry.easing, 1.0f, nullptr));
    }
}

TEST(CompositionWeight_CustomCurve) {
    SystemAllocator allocator;
    // 커브의 시간 범위 [2, 4]에 비율 0~1을 맞춘다.
    TangentCurve curve(allocator);
    REQUIRE(curve.TryAddKey(2.0f, 0.25f) && curve.TryAddKey(4.0f, 0.75f));
    CHECK(Near(EvaluateBlendEasing(BlendEasing::Custom, 0.0f, &curve), 0.25f, Tolerance));
    CHECK(Near(EvaluateBlendEasing(BlendEasing::Custom, 0.5f, &curve), curve.Evaluate(3.0f),
               Tolerance));
    CHECK(Near(EvaluateBlendEasing(BlendEasing::Custom, 1.0f, &curve), 0.75f, Tolerance));

    // 값은 0~1로 자른다.
    TangentCurve wide(allocator);
    REQUIRE(wide.TryAddKey(0.0f, -1.0f) && wide.TryAddKey(1.0f, 2.0f));
    CHECK(EvaluateBlendEasing(BlendEasing::Custom, 0.0f, &wide) == 0.0f);
    CHECK(EvaluateBlendEasing(BlendEasing::Custom, 1.0f, &wide) == 1.0f);

    // 키가 하나면 늘 그 값이다.
    TangentCurve single(allocator);
    REQUIRE(single.TryAddKey(5.0f, 0.5f));
    CHECK(EvaluateBlendEasing(BlendEasing::Custom, 0.0f, &single) == 0.5f);
    CHECK(EvaluateBlendEasing(BlendEasing::Custom, 1.0f, &single) == 0.5f);
}

TEST(CompositionWeight_Span) {
    AnimationCompositionWeightSpan blendIn;
    blendIn.startTime = 10.0;
    blendIn.blendTime = 0.5;
    blendIn.easing = BlendEasing::Linear;
    CHECK(EvaluateAnimationCompositionWeight(blendIn, 9.0) == 0.0f);
    CHECK(EvaluateAnimationCompositionWeight(blendIn, 10.0) == 0.0f);
    CHECK(EvaluateAnimationCompositionWeight(blendIn, 10.25) == 0.5f);
    CHECK(EvaluateAnimationCompositionWeight(blendIn, 10.5) == 1.0f);
    CHECK(EvaluateAnimationCompositionWeight(blendIn, 100.0) == 1.0f);

    // 블렌드 인 중에 정지하면 그 순간의 가중에서 이어진다.
    AnimationCompositionWeightSpan stop = blendIn;
    stop.startTime = 10.25;
    stop.from = EvaluateAnimationCompositionWeight(blendIn, stop.startTime);
    stop.to = 0.0f;
    CHECK(EvaluateAnimationCompositionWeight(stop, 10.25) == 0.5f);
    CHECK(EvaluateAnimationCompositionWeight(stop, 10.5) == 0.25f);
    CHECK(EvaluateAnimationCompositionWeight(stop, 10.75) == 0.0f);

    // 블렌드 시간이 0이면 바로 끝 값이다.
    stop.blendTime = 0.0;
    CHECK(EvaluateAnimationCompositionWeight(stop, 10.25) == 0.0f);

    // 중간 가중에서 시작하는 변화도 곡선을 따른다. Hermite의 0.25는 0.15625다.
    AnimationCompositionWeightSpan partial;
    partial.from = 0.75f;
    partial.to = 0.25f;
    partial.blendTime = 1.0;
    CHECK(Near(EvaluateAnimationCompositionWeight(partial, 0.25), 0.75f - 0.5f * 0.15625f,
               Tolerance));
}

TEST(CompositionWeight_AutoBlendOutReachesZero) {
    constexpr float BlendTimes[] = {0.05f, 0.1f, 0.25f, 0.3f, 10.0f};
    // 이진 소수가 아닌 끝 시간이다. 앞은 블렌드가 마지막 섹션에 들어가고, 뒤는 들어가지 않는다.
    constexpr AnimationCompositionEnd Ends[] = {{0.71 / 3.3 + 0.42 / 3.3, 0.71 / 3.3},
                                                {97.3, 90.1}};
    for (const AnimationCompositionEnd& end : Ends) {
        for (const float blendTime : BlendTimes) {
            const auto blendOut = FindAnimationCompositionBlendOut(end, blendTime, -1.0f);
            AnimationCompositionWeightSpan span;
            span.startTime = blendOut.startTime;
            span.from = 1.0f;
            span.to = 0.0f;
            span.blendTime = blendOut.duration;
            span.easing = BlendEasing::Linear;
            CHECK(EvaluateAnimationCompositionWeight(span, blendOut.startTime) == 1.0f);
            CHECK(EvaluateAnimationCompositionWeight(span, end.endedAt) == 0.0f);
        }
    }
}

} // namespace composition_weight_tests_file
} // namespace rocks::test
