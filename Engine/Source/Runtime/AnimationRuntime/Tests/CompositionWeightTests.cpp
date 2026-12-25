#include <AnimationRuntime/Composition/AnimationCompositionLocation.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Curves/TangentCurve.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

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

// 본 넷의 scale이 0, 0.5, 1, 2인 프로필 Time(TimeFactor)과 Weight(WeightFactor)가 있는 메시다.
struct BoneWeightFixture {
    BoneWeightFixture() noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), bones(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        for (const StringView name : {"a", "b", "c", "d"}) {
            ready = ready && AddBone(N(name));
        }

        PoseSkeletonReport report(allocator);
        ready = ready && AddProfile("Time", BoneBlendProfileMode::TimeFactor) &&
                AddProfile("Weight", BoneBlendProfileMode::WeightFactor) &&
                BuildPoseSkeleton(mesh, skeleton, bones, report);
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBone(Name name) noexcept {
        const int32 parent = mesh.bones.bones.IsEmpty()
                                 ? NoParentBone
                                 : static_cast<int32>(mesh.bones.bones.Size() - 1);
        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = name;
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(Transform::Identity())) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    bool AddProfile(StringView name, BoneBlendProfileMode mode) noexcept {
        BoneBlendProfile profile(allocator);
        profile.name = N(name);
        profile.mode = mode;
        // 적지 않은 c는 1이다.
        for (const BoneBlendScale& scale :
             {BoneBlendScale{N("a"), 0.0f}, BoneBlendScale{N("b"), 0.5f},
              BoneBlendScale{N("d"), 2.0f}}) {
            if (!profile.bones.TryPushBack(scale)) {
                return false;
            }
        }

        return skeleton.blendProfiles.TryPushBack(Move(profile)).IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    bool ready = false;
};

struct StepCase {
    StringView profile;
    float from;
    float to;
    float alpha;
    BlendEasing easing = BlendEasing::Linear;
};

// 단계들을 차례로 진행한 뒤 본 a, b, c, d의 가중이다. 비어 있는 단계 뒤는 없다.
struct BoneWeightCase {
    StepCase steps[3];
    usize count;
    float expected[4];
};

constexpr float MinWeight = 1.0e-5f;

constexpr BoneWeightCase BoneWeightCases[] = {
    // 새 재생의 블렌드 인(UE CalculateBoneWeight의 식으로 구한 값이다)
    {{{"Time", 0.0f, 1.0f, 0.0f}}, 1, {1.0f, MinWeight, 0.0f, 0.0f}},
    {{{"Time", 0.0f, 1.0f, 0.25f}}, 1, {1.0f, 0.5f, 0.25f, 0.25f}},
    {{{"Time", 0.0f, 1.0f, 0.75f}}, 1, {1.0f, 1.0f, 0.75f, 0.75f}},
    {{{"Time", 0.0f, 1.0f, 0.125f, BlendEasing::Hermite}},
     1,
     {1.0f, 0.15625f, 0.04296875f, 0.04296875f}},
    {{{"Weight", 0.0f, 1.0f, 0.0f}}, 1, {MinWeight, MinWeight, MinWeight, MinWeight}},
    {{{"Weight", 0.0f, 1.0f, 0.25f}}, 1, {MinWeight, 0.125f, 0.25f, 0.5f}},
    // 다 끝난 뒤의 정지
    {{{"Time", 1.0f, 0.0f, 0.25f}}, 1, {MinWeight, 0.5f, 0.75f, 0.75f}},
    {{{"Time", 1.0f, 0.0f, 0.5f}}, 1, {MinWeight, MinWeight, 0.5f, 0.5f}},
    {{{"Weight", 1.0f, 0.0f, 0.25f}}, 1, {MinWeight, 0.375f, 0.75f, 1.5f}},
    // 블렌드 인 도중의 정지: b는 이미 0.5까지 왔다. 여기까지 UE와 같다.
    {{{"Time", 0.0f, 1.0f, 0.25f}, {"Time", 0.25f, 0.0f, 0.0f}},
     2,
     {MinWeight, 0.5f, 0.25f, 0.25f}},
    {{{"Time", 0.0f, 1.0f, 0.25f}, {"Time", 0.25f, 0.0f, 0.25f}},
     2,
     {MinWeight, 0.25f, 0.1875f, 0.1875f}},
    {{{"Weight", 0.0f, 1.0f, 0.25f}, {"Weight", 0.25f, 0.0f, 0.25f}},
     2,
     {MinWeight, 0.09375f, 0.1875f, 0.375f}},
    // 내려가다가 다시 올라간다.
    {{{"Time", 1.0f, 0.0f, 0.25f}, {"Time", 0.75f, 1.0f, 0.0f}}, 2, {1.0f, 0.5f, 0.75f, 0.75f}},
    {{{"Time", 1.0f, 0.0f, 0.25f}, {"Time", 0.75f, 1.0f, 0.25f}},
     2,
     {1.0f, 0.75f, 0.8125f, 0.8125f}},
    // 내려가는 중에 더 빨리 끝나는 블렌드로 바꾼다.
    {{{"Time", 1.0f, 0.0f, 0.25f}, {"Time", 0.75f, 0.0f, 0.25f}},
     2,
     {MinWeight, 0.25f, 0.5625f, 0.5625f}},
    // 프로필이나 곡선이 달라져도 와 있던 곳에서 잇는다.
    {{{"Time", 0.0f, 1.0f, 0.25f}, {"", 0.25f, 0.0f, 0.5f}}, 2, {0.5f, 0.25f, 0.125f, 0.125f}},
    {{{"", 0.0f, 1.0f, 0.25f}, {"Time", 0.25f, 0.0f, 0.25f}},
     2,
     {MinWeight, 0.125f, 0.1875f, 0.1875f}},
    {{{"Time", 0.0f, 1.0f, 0.25f, BlendEasing::Hermite}, {"Time", 0.15625f, 0.0f, 0.0f}},
     2,
     {MinWeight, 0.5f, 0.15625f, 0.15625f}},
    {{{"Weight", 0.0f, 1.0f, 0.5f}, {"Time", 0.5f, 0.0f, 0.0f}}, 2, {MinWeight, 0.25f, 0.5f, 1.0f}},
    // 세 단계
    {{{"Time", 0.0f, 1.0f, 0.25f}, {"Time", 0.25f, 0.0f, 0.25f}, {"Time", 0.1875f, 1.0f, 0.125f}},
     3,
     {1.0f, 0.4375f, 0.2890625f, 0.2890625f}},
    // 메시에 없는 프로필과 단계가 없는 재생은 재생 가중 그대로다.
    {{{"Missing", 0.0f, 1.0f, 0.25f}}, 1, {0.25f, 0.25f, 0.25f, 0.25f}},
};

TEST(CompositionWeight_BoneProfile) {
    constexpr uint16 Bones[] = {0, 1, 2, 3};
    BoneWeightFixture fixture;
    REQUIRE(fixture.ready);
    for (const BoneWeightCase& item : BoneWeightCases) {
        AnimationCompositionBlendSteps steps;
        for (usize index = 0; index < item.count; ++index) {
            const StepCase& source = item.steps[index];
            AnimationCompositionBlendStep step;
            step.boneProfile = source.profile.IsEmpty() ? Name{} : fixture.N(source.profile);
            step.from = source.from;
            step.to = source.to;
            step.alpha = source.alpha;
            step.easing = source.easing;
            steps.PushBack(step);
        }

        const StepCase& last = item.steps[item.count - 1];
        const float weight = last.from + (last.to - last.from) *
                                             EvaluateBlendEasing(last.easing, last.alpha, nullptr);
        float weights[4] = {};
        EvaluateBoneBlendWeights(fixture.bones, steps, weight, Bones, weights);
        for (usize bone = 0; bone < 4; ++bone) {
            CHECK(Near(weights[bone], item.expected[bone], Tolerance));
        }
    }

    // 목록 밖의 본은 쓰지 않는다. 단계가 없으면 재생 가중이다.
    constexpr uint16 Listed[] = {1};
    float weights[4] = {-1.0f, -1.0f, -1.0f, -1.0f};
    EvaluateBoneBlendWeights(fixture.bones, {}, 0.75f, Listed, weights);
    CHECK(weights[0] == -1.0f && weights[1] == 0.75f && weights[2] == -1.0f && weights[3] == -1.0f);
}

// 앞서간 본도 Custom 커브에서 자기 시간의 값을 읽는다.
TEST(CompositionWeight_BoneProfileCustomCurve) {
    constexpr uint16 Bones[] = {0, 1, 2, 3};
    BoneWeightFixture fixture;
    TangentCurve curve(fixture.allocator);
    REQUIRE(fixture.ready && curve.TryAddKey(0.0f, 0.0f) && curve.TryAddKey(2.0f, 0.25f) &&
            curve.TryAddKey(4.0f, 1.0f));
    AnimationCompositionBlendStep step;
    step.boneProfile = fixture.N("Time");
    step.alpha = 0.25f;
    step.easing = BlendEasing::Custom;
    step.customCurve = &curve;
    AnimationCompositionBlendSteps steps;
    steps.PushBack(step);
    const float weight = EvaluateBlendEasing(BlendEasing::Custom, 0.25f, &curve);
    float weights[4] = {};
    EvaluateBoneBlendWeights(fixture.bones, steps, weight, Bones, weights);
    CHECK(weights[0] == 1.0f && Near(weights[1], 0.25f, Tolerance) && weights[2] == weight &&
          weights[3] == weight);
}

TEST(CompositionWeight_AlphaClamps) {
    AnimationCompositionWeightSpan span;
    span.startTime = 2.0;
    span.blendTime = 0.5;
    CHECK(AnimationCompositionBlendAlpha(span, 1.0) == 0.0f);
    CHECK(AnimationCompositionBlendAlpha(span, 2.125) == 0.25f);
    CHECK(AnimationCompositionBlendAlpha(span, 9.0) == 1.0f);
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
