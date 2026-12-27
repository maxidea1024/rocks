#include <Animation/Composition/BlendEasing.h>
#include <AnimationRuntime/BoneTransitionProgress.h>
#include <AnimationRuntime/BoneTransitionWeight.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <AnimationRuntime/PoseBlendProfile.h>
#include <Curves/TangentCurve.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 본별 프로필로 섞을 때의 가중이다(Docs/Design/AnimationGraph 17.3절).
namespace rocks::test {
namespace bone_transition_weight_tests {

constexpr float Tolerance = 1.0e-5f;

// 본마다의 배율이다. 평가하는 본은 앞의 넷이다.
constexpr float Scales[] = {1.0f, 0.5f, 0.0f, 2.0f, 0.5f};
constexpr uint16 Evaluated[] = {0, 1, 2, 3};
constexpr usize ScaleCount = 5;
constexpr usize EvaluatedCount = 4;
constexpr float Untouched = -7.0f;

struct WeightScene {
    explicit WeightScene(BoneBlendProfileMode mode) noexcept : profile(allocator) {
        profile.mode = mode;
        CHECK(profile.scales.TryAppend(Span<const float>(Scales, ScaleCount)));
    }

    // 평가하는 본의 비율이 expected와 같고 나머지 칸은 그대로다.
    bool Matches(const BoneTransitionProgress& progress,
                 const float (&expected)[EvaluatedCount]) noexcept {
        float weights[ScaleCount];
        for (float& weight : weights) {
            weight = Untouched;
        }

        EvaluateBoneTransitionWeights(profile, progress,
                                      Span<const uint16>(Evaluated, EvaluatedCount),
                                      Span<float>(weights, ScaleCount));
        bool matches = weights[EvaluatedCount] == Untouched;
        for (usize bone = 0; bone < EvaluatedCount; ++bone) {
            matches = matches && Near(weights[bone], expected[bone], Tolerance);
        }

        return matches;
    }

    SystemAllocator allocator;
    PoseBlendProfile profile;
};

BoneTransitionProgress Linear(float alpha) noexcept {
    BoneTransitionProgress progress;
    progress.alpha = alpha;
    return progress;
}

// 배율이 1보다 작은 본이 먼저 끝난다. 1보다 커도 늦어지지 않는다.
TEST(BoneTransitionWeight_TimeFactor) {
    WeightScene scene(BoneBlendProfileMode::TimeFactor);
    CHECK(scene.Matches(Linear(0.0f), {0.0f, 0.0f, 1.0f, 0.0f}));
    CHECK(scene.Matches(Linear(0.25f), {0.25f, 0.5f, 1.0f, 0.25f}));
    CHECK(scene.Matches(Linear(0.5f), {0.5f, 1.0f, 1.0f, 0.5f}));
    CHECK(scene.Matches(Linear(0.75f), {0.75f, 1.0f, 1.0f, 0.75f}));
    CHECK(scene.Matches(Linear(1.0f), {1.0f, 1.0f, 1.0f, 1.0f}));
}

// 곡선은 본의 시간 비율에 적용한다. 전체 비율에 적용한 뒤 나누지 않는다.
TEST(BoneTransitionWeight_TimeFactorEasesTheBoneTime) {
    WeightScene scene(BoneBlendProfileMode::TimeFactor);
    BoneTransitionProgress progress = Linear(0.25f);
    progress.easing = BlendEasing::Hermite;
    // Hermite는 t²(3 − 2t)다.
    CHECK(scene.Matches(progress, {0.15625f, 0.5f, 1.0f, 0.15625f}));

    TangentCurve curve(scene.allocator);
    REQUIRE(curve.TryAddKey(0.0f, 0.75f) && curve.TryAddKey(1.0f, 0.75f));
    progress.easing = BlendEasing::Custom;
    progress.customCurve = &curve;
    const float eased = EvaluateBlendEasing(BlendEasing::Custom, 0.5f, &curve);
    CHECK(Near(eased, 0.75f, Tolerance));
    CHECK(Near(EvaluateBoneBlendEasing(progress, 0.5f), eased, Tolerance));
}

// 들어오는 쪽은 배율을 곱하고 나가는 쪽은 나눈 뒤 합이 1이 되게 한다.
TEST(BoneTransitionWeight_WeightFactor) {
    WeightScene scene(BoneBlendProfileMode::WeightFactor);
    // 배율 0.5: 0.125 ÷ (0.125 + 1.5), 배율 2: 0.5 ÷ (0.5 + 0.375)다.
    CHECK(scene.Matches(Linear(0.25f), {0.25f, 0.125f / 1.625f, 0.0f, 0.5f / 0.875f}));
    CHECK(scene.Matches(Linear(0.5f), {0.5f, 0.25f / 1.25f, 0.0f, 1.0f / 1.25f}));
    CHECK(scene.Matches(Linear(0.75f), {0.75f, 0.375f / 0.875f, 0.0f, 1.5f / 1.625f}));
}

// 전환의 두 끝에서 앞뒤의 pose와 이어진다. 배율 0인 본만 끝나는 순간에 바뀐다.
TEST(BoneTransitionWeight_WeightFactorEnds) {
    // 0이 되지 않게 남기는 가중만큼 다르다.
    constexpr float EndTolerance = 1.0e-4f;
    for (const float scale : {0.5f, 1.0f, 2.0f}) {
        for (const float alpha : {0.0f, 1.0f}) {
            const float in = ScaleIncomingBoneWeight(alpha, scale);
            const float out = ScaleOutgoingBoneWeight(1.0f - alpha, scale);
            CHECK(in > 0.0f && out > 0.0f);
            CHECK(Near(in / (in + out), alpha, EndTolerance));
        }
    }

    CHECK(ScaleIncomingBoneWeight(1.0f, 0.0f) > 0.0f);
    CHECK(ScaleOutgoingBoneWeight(0.0f, 0.0f) == 1.0f);
}

} // namespace bone_transition_weight_tests
} // namespace rocks::test
