#include "BlendPlayerTestSupport.h"

#include <Animation/ClipPlaybackAttribute.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <AnimationRuntime/Blend/AnimationBlendEvaluation.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR7c 시험이다(Docs/Design/AnimationRuntime 10.3, 10.4절): 블렌드 스페이스가 속성을 자세와 같은
// 가중으로 섞는지.
namespace rocks::test {
namespace blend_attribute_tests_file {

using namespace blend_player_fixture;

using Type = AnimationAttributeType;

constexpr float Tolerance = 1.0e-4f;

struct BlendAttributeScene : BlendPlayerScene {
    explicit BlendAttributeScene(uint32 boneCount = 2) noexcept
        : BlendPlayerScene(boneCount), out(allocator) {
    }

    bool AddFloat(usize clip, StringView bone, StringView name, float value) noexcept {
        ClipPlaybackAttribute attribute = New(bone, name, Type::Float);
        return attribute.times.TryPushBack(0.0f) && attribute.numbers.TryPushBack(value) &&
               Clip(clip).playback.attributes.TryPushBack(rocks::Move(attribute));
    }

    bool AddInt(usize clip, StringView bone, StringView name, int32 value) noexcept {
        ClipPlaybackAttribute attribute = New(bone, name, Type::Int);
        return attribute.times.TryPushBack(0.0f) && attribute.integers.TryPushBack(value) &&
               Clip(clip).playback.attributes.TryPushBack(rocks::Move(attribute));
    }

    ClipPlaybackAttribute New(StringView bone, StringView name, Type type) noexcept {
        ClipPlaybackAttribute attribute(allocator);
        attribute.bone = N(bone);
        attribute.name = N(name);
        attribute.type = type;
        return attribute;
    }

    Result<void> Evaluate() noexcept {
        return EvaluateAnimationBlendAttributes(required, data, bindings.View(), player, modes, out,
                                                scratch);
    }

    bool IsFloat(uint16 bone, StringView name, float expected) noexcept {
        const AnimationAttributeValue* value = out.Find({bone, N(name), Type::Float});
        return value != nullptr && Near(value->Get<float>(), expected, Tolerance);
    }

    bool IsInt(uint16 bone, StringView name, int32 expected) noexcept {
        const AnimationAttributeValue* value = out.Find({bone, N(name), Type::Int});
        return value != nullptr && value->Get<int32>() == expected;
    }

    AnimationAttributeSet out;
    const AnimationAttributeBlendModeTable* modes = nullptr;
};

TEST(BlendAttributes_UseTheSampleWeights) {
    BlendAttributeScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 1) && scene.AddStill(1, 1) &&
            scene.AddFloat(0, "child", "Glow", 2.0f) && scene.AddFloat(1, "child", "Glow", 6.0f) &&
            scene.AddFloat(1, "root", "Heat", 8.0f) && scene.AddInt(0, "child", "Step", 9) &&
            scene.AddInt(1, "child", "Step", 3) && scene.AddInt(1, "child", "Count", 3) &&
            scene.AddInt(0, "child", "Count", 9) && scene.AddSample(0) && scene.AddSample(1) &&
            scene.AddSample(2) && scene.Start());
    AnimationAttributeBlendModeTable modes(scene.allocator);
    REQUIRE(modes.TrySet(scene.N("Step"), AnimationAttributeBlendMode::Override));
    scene.modes = &modes;
    scene.Advance(0.25, 0.1);
    REQUIRE(scene.player.Samples().Size() == 2 && scene.Evaluate());
    CHECK(scene.out.Size() == 4);
    CHECK(scene.IsFloat(Child, "Glow", 3.0f) && scene.IsFloat(Root, "Heat", 2.0f));
    // 0.75 · 9 + 0.25 · 3 = 7.5
    CHECK(scene.IsInt(Child, "Step", 9) && scene.IsInt(Child, "Count", 8));

    // 표본이 하나면 그 클립의 것이다.
    scene.Advance(1.0, 0.1);
    REQUIRE(scene.player.Samples().Size() == 1 && scene.Evaluate());
    CHECK(scene.out.Size() == 4 && scene.IsFloat(Child, "Glow", 6.0f) &&
          scene.IsInt(Child, "Step", 3));
    CHECK(scene.out.Find({Child, scene.N("Step"), Type::Int}) != nullptr);
    for (const AnimationAttribute& attribute : scene.out.Values()) {
        CHECK(attribute.mode == modes.ModeOf(attribute.key.name));
    }

    // 속성이 없는 클립이면 앞의 것이 남지 않는다.
    scene.Advance(2.0, 0.1);
    REQUIRE(scene.player.Samples().Size() == 1 && scene.Evaluate());
    CHECK(scene.out.IsEmpty());
}

// 본별 속도가 있으면 본마다 자기 가중으로 섞는다. 전체 가중이 0이 된 표본도 본별 가중이 남아 있으면
// 섞는다.
TEST(BlendAttributes_UseTheBoneWeights) {
    BlendAttributeScene scene(3);
    AnimationBlendBoneSpeed speed;
    speed.bone = scene.N("child");
    speed.speed = 1.0f;
    scene.data.weightSpeed = 4.0f;
    scene.data.weightEaseInOut = false;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 1));
    for (const StringView bone : {StringView("root"), StringView("child"), StringView("tip")}) {
        REQUIRE(scene.AddFloat(0, bone, "Glow", 8.0f));
    }

    REQUIRE(scene.AddFloat(1, "child", "Heat", 8.0f) && scene.AddSample(0) && scene.AddSample(1) &&
            scene.data.boneSpeeds.TryPushBack(speed) && scene.Start());
    scene.Advance(0.0, 0.25);
    bool sawBoth = false;
    bool sawResidual = false;
    for (uint32 frame = 0; frame < 16; ++frame) {
        scene.Advance(1.0, 0.0625);
        REQUIRE(scene.Evaluate());
        const AnimationBlendSamplePlayback fading = scene.Of(0);
        if (scene.player.Samples().Size() < 2) {
            continue;
        }

        const float boneWeight = scene.player.BoneWeights(0)[0];
        if (fading.weight > 0.0f) {
            sawBoth = true;
            CHECK(scene.IsFloat(Root, "Glow", 8.0f * fading.weight));
        } else {
            sawResidual = true;
            CHECK(scene.out.Find({Root, scene.N("Glow"), Type::Float}) == nullptr);
        }

        // child의 속도는 자손도 따른다.
        CHECK(scene.IsFloat(Child, "Glow", 8.0f * boneWeight) &&
              scene.IsFloat(2, "Glow", 8.0f * boneWeight));
        CHECK(scene.IsFloat(Child, "Heat", 8.0f * scene.player.BoneWeights(1)[0]));
    }

    CHECK(sawBoth && sawResidual);
}

// 가산 블렌드는 차이를 낸다. 평가 목록에 없는 본의 속성은 없다.
TEST(BlendAttributes_AdditiveAndRequiredBones) {
    BlendAttributeScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 1) && scene.AddStill(1, 1) &&
            scene.AddFloat(0, "child", "Glow", 5.0f) && scene.AddFloat(1, "child", "Glow", 9.0f) &&
            scene.AddFloat(2, "child", "Glow", 1.0f) && scene.AddFloat(0, "root", "Glow", 2.0f) &&
            scene.AddSample(0) && scene.AddSample(1));
    scene.data.additiveType = AdditiveType::LocalSpace;
    for (const usize clip : {usize(0), usize(1)}) {
        scene.Clip(clip).additiveType = AdditiveType::LocalSpace;
        scene.Clip(clip).additiveBasePose = AdditiveBasePose::Scaled;
        scene.data.clips[clip].baseClip = 2;
    }

    REQUIRE(scene.Start());
    scene.Advance(0.25, 0.1);
    REQUIRE(scene.Evaluate());
    CHECK(scene.IsFloat(Child, "Glow", 5.0f) && scene.IsFloat(Root, "Glow", 1.5f));

    RequiredBonesInput input;
    const uint16 onlyRoot[] = {Root};
    input.lodRequiredBones = onlyRoot;
    REQUIRE(BuildRequiredBones(scene.bones, input, scene.required) && scene.Evaluate());
    CHECK(scene.out.Size() == 1 && scene.IsFloat(Root, "Glow", 1.5f));
}

TEST(BlendAttributes_Allocation) {
    constexpr uint32 MaxAttempts = 100;
    BlendAttributeScene scene;
    REQUIRE(scene.AddStill(1, 1) && scene.AddStill(1, 1) &&
            scene.AddFloat(0, "child", "Glow", 2.0f) && scene.AddFloat(1, "child", "Heat", 6.0f) &&
            scene.AddFloat(1, "root", "Heat", 8.0f) && scene.AddSample(0) && scene.AddSample(1) &&
            scene.Start());
    scene.Advance(0.5, 0.1);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationBlendScratch fresh(scene.failing);
        REQUIRE(fresh.Prepare(scene.data, scene.bones));
        AnimationAttributeSet out(scene.failing);
        scene.failing.FailOnAttempt(attempt);
        const auto evaluate = [&]() noexcept {
            return EvaluateAnimationBlendAttributes(scene.required, scene.data,
                                                    scene.bindings.View(), scene.player, nullptr,
                                                    out, fresh);
        };
        const auto evaluated = evaluate();
        scene.failing.DisableFailure();
        if (evaluated) {
            const uint64 before = scene.failing.Attempts();
            REQUIRE(evaluate());
            CHECK(scene.failing.Attempts() == before);
            break;
        }

        CHECK(evaluated.Error() == ErrorCode::OutOfMemory);
        REQUIRE(evaluate());
        CHECK(out.Size() == 3);
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

} // namespace blend_attribute_tests_file
} // namespace rocks::test
