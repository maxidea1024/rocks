#include "BlendPlayerTestSupport.h"

#include <AnimationRuntime/Blend/AnimationBlendEvaluation.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseBlend.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AB4 시험이다(Docs/Design/AnimationBlend 6.5, 8.2절): 표본의 자세와 커브 섞기.
namespace rocks::test {
namespace blend_evaluation_tests_file {

using namespace blend_player_fixture;

constexpr float Tolerance = 1.0e-4f;

Quat Yaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

bool SameBits(const Transform3f& a, const Transform3f& b) noexcept {
    return a.rotation.x == b.rotation.x && a.rotation.y == b.rotation.y &&
           a.rotation.z == b.rotation.z && a.rotation.w == b.rotation.w &&
           a.translation.x == b.translation.x && a.translation.y == b.translation.y &&
           a.translation.z == b.translation.z && a.scale.x == b.scale.x && a.scale.y == b.scale.y &&
           a.scale.z == b.scale.z;
}

struct EvaluationScene : BlendPlayerScene {
    EvaluationScene() noexcept : out(allocator), expected(allocator), curves(allocator) {
    }

    bool Begin() noexcept {
        return Start() && out.TryResize(bones.BoneCount()) &&
               expected.TryResize(bones.BoneCount()) && curves.TryReserve(8);
    }

    void Evaluate(bool extractRootMotion = false) noexcept {
        EvaluateAnimationBlend(bones, required, data, bindings.View(), player, extractRootMotion,
                               out.View(), scratch);
    }

    bool EvaluateCurves() noexcept {
        return EvaluateAnimationBlendCurves(data, bindings.View(), player, curves, scratch).IsOk();
    }

    // 클립 하나를 바로 평가한 자세다.
    void EvaluateClip(uint32 clip, double seconds, Span<Transform3f> local) noexcept {
        ClipPoseContext context;
        context.seconds = seconds;
        EvaluateClipPose(bones, bindings[clip], data.clips[clip].data->playback, required, context,
                         local, scratch.component.View());
    }

    bool SameAsExpected() const noexcept {
        for (usize bone = 0; bone < out.Size(); ++bone) {
            if (!SameBits(out[bone], expected[bone])) {
                return false;
            }
        }

        return true;
    }

    // child의 회전이 움직이는 1초 클립과 2초 클립, root가 움직이는 클립이다.
    bool AddClips() noexcept {
        const FrameRate second = FrameRate::TryCreate(1, 1).Value();
        return AddClip(second, Child, Vec3(0.0f, 10.0f, 0.0f), Vec3(3.0f, 12.0f, 1.0f),
                       Yaw(80.0f)) &&
               AddClip(FrameRate::TryCreate(1, 2).Value(), Child, Vec3(1.0f, 9.0f, 0.0f),
                       Vec3(0.0f, 20.0f, 5.0f), Yaw(-150.0f)) &&
               AddMover(1, 1, 8.0f);
    }

    Array<Transform3f> out;
    Array<Transform3f> expected;
    CurveSet curves;
};

// 표본이 하나면 클립 하나의 평가와, 여럿이면 BlendPoses의 결과와 bit까지 같다.
TEST(BlendEvaluation_MatchesClipsAndBlendPoses) {
    EvaluationScene scene;
    REQUIRE(scene.AddClips() && scene.AddSample(0) && scene.AddSample(1) && scene.AddSample(2) &&
            scene.Begin());
    scene.Advance(1.0, 0.7);
    REQUIRE(scene.player.Samples().Size() == 1);
    scene.Evaluate();
    scene.EvaluateClip(1, scene.Of(1).travel.endSeconds, scene.expected.View());
    CHECK(scene.SameAsExpected());

    for (const double input : {0.3, 0.5, 1.25}) {
        scene.Advance(input, 0.21);
        const Span<const AnimationBlendSamplePlayback> samples = scene.player.Samples();
        REQUIRE(samples.Size() == 2);
        scene.Evaluate();
        Array<Transform3f> poses(scene.allocator);
        const usize boneCount = scene.bones.BoneCount();
        REQUIRE(poses.TryResize(boneCount * samples.Size()));
        for (usize index = 0; index < samples.Size(); ++index) {
            scene.EvaluateClip(scene.data.samples[samples[index].sample].clip,
                               samples[index].travel.endSeconds,
                               poses.View().Slice(index * boneCount, boneCount));
        }

        const Span<const Transform3f> list[] = {poses.View().Slice(0, boneCount),
                                                poses.View().Slice(boneCount, boneCount)};
        const float weights[] = {samples[0].weight, samples[1].weight};
        BlendPoses(list, weights, scene.required.Evaluate(), scene.expected.View());
        CHECK(scene.SameAsExpected());
    }
}

// 가중 완화로 표본이 셋 넘게 남아도 BlendPoses와 bit까지 같다.
TEST(BlendEvaluation_ManySamples) {
    EvaluationScene scene;
    REQUIRE(scene.AddClips());
    for (const uint32 clip : {0u, 1u, 2u, 1u, 0u}) {
        REQUIRE(scene.AddSample(clip, clip == 1 ? -1.0f : 1.0f));
    }

    scene.data.weightSpeed = 1.0f;
    REQUIRE(scene.Begin());
    const usize boneCount = scene.bones.BoneCount();
    usize most = 0;
    for (uint32 frame = 0; frame < 60; ++frame) {
        scene.Advance(static_cast<double>((frame * 7) % 40) / 10.0, 0.05);
        scene.Evaluate();
        const Span<const AnimationBlendSamplePlayback> samples = scene.player.Samples();
        most = math::Max(most, samples.Size());
        if (samples.Size() < 2) {
            continue;
        }

        Array<Transform3f> poses(scene.allocator);
        Array<Span<const Transform3f>> views(scene.allocator);
        Array<float> weights(scene.allocator);
        REQUIRE(poses.TryResize(boneCount * samples.Size()));
        for (usize index = 0; index < samples.Size(); ++index) {
            const Span<Transform3f> pose = poses.View().Slice(index * boneCount, boneCount);
            scene.EvaluateClip(scene.data.samples[samples[index].sample].clip,
                               samples[index].travel.endSeconds, pose);
            REQUIRE(views.TryPushBack(pose) && weights.TryPushBack(samples[index].weight));
        }

        BlendPoses(views.View(), weights.View(), scene.required.Evaluate(), scene.expected.View());
        CHECK(scene.SameAsExpected());
    }

    CHECK(most >= 4);
}

TEST(BlendEvaluation_FrozenAndRootMotion) {
    EvaluationScene scene;
    REQUIRE(scene.AddClips() && scene.AddFrame(0, 0.25f) && scene.AddSample(2) && scene.Begin());
    scene.Advance(0.0, 5.0);
    scene.Evaluate();
    scene.EvaluateClip(0, 0.25, scene.expected.View());
    CHECK(scene.SameAsExpected());
    CHECK(Near(scene.out[Child].translation.x, 0.75f, Tolerance));

    // root motion을 뽑으면 root를 고정한다.
    scene.player.SetPosition(scene.data, 0.0);
    scene.Advance(1.0, 0.5);
    scene.Evaluate();
    CHECK(Near(scene.out[Root].translation.x, 4.0f, Tolerance));
    scene.Evaluate(true);
    CHECK(Near(scene.out[Root].translation.x, 0.0f, Tolerance));
}

// 가산 블렌드의 결과는 섞은 차이값이다.
TEST(BlendEvaluation_Additive) {
    EvaluationScene scene;
    REQUIRE(scene.AddClips());
    for (const uint32 clip : {0u, 1u}) {
        scene.Clip(clip).additiveType = AdditiveType::LocalSpace;
        scene.Clip(clip).additiveBasePose = AdditiveBasePose::RefPose;
    }

    REQUIRE(scene.AddCurve(0, "Aim", 4.0f, 4.0f));
    scene.data.additiveType = AdditiveType::LocalSpace;
    REQUIRE(scene.AddFrame(0, 1.0f) && scene.AddFrame(1, 0.0f) && scene.Begin());
    scene.Advance(0.25, 0.1);
    scene.Evaluate();
    // 차이는 (3, 2, 1)과 (1, −1, 0)이다. scale의 차이는 0이다.
    CHECK(Near(scene.out[Child].translation.x, 2.5f, Tolerance) &&
          Near(scene.out[Child].translation.y, 1.25f, Tolerance) &&
          Near(scene.out[Child].translation.z, 0.75f, Tolerance));
    CHECK(Near(scene.out[Child].scale.x, 0.0f, Tolerance));
    REQUIRE(scene.EvaluateCurves());
    CHECK(Near(scene.curves.Get(scene.N("Aim")), 3.0f, Tolerance));

    // 기준 클립이 없으면 차이 없음이다.
    scene.Clip(0).additiveBasePose = AdditiveBasePose::Scaled;
    scene.Advance(0.0, 0.1);
    scene.Evaluate();
    CHECK(Near(scene.out[Child].translation.x, 0.0f, Tolerance) &&
          Near(math::Abs(scene.out[Child].rotation.w), 1.0f, Tolerance));
    REQUIRE(scene.EvaluateCurves());
    CHECK(scene.curves.Size() == 0);
}

TEST(BlendEvaluation_Curves) {
    EvaluationScene scene;
    REQUIRE(scene.AddClips() && scene.AddCurve(0, "Glow", 0.0f, 8.0f) &&
            scene.AddCurve(1, "Glow", 2.0f, 2.0f) && scene.AddCurve(1, "Heat", 4.0f, 4.0f) &&
            scene.AddSample(0) && scene.AddSample(1) && scene.AddSample(2) && scene.Begin());
    scene.Advance(0.0, 0.5);
    REQUIRE(scene.EvaluateCurves());
    CHECK(scene.curves.Size() == 1 && scene.curves.Get(scene.N("Glow")) == 4.0f);

    // 한쪽에만 있는 이름은 다른 쪽을 0으로 본다. 앞 결과는 남지 않는다.
    scene.Advance(0.25, 0.0);
    REQUIRE(scene.EvaluateCurves());
    CHECK(scene.curves.Size() == 2 &&
          Near(scene.curves.Get(scene.N("Glow")), 0.75f * 4.0f + 0.25f * 2.0f, Tolerance) &&
          Near(scene.curves.Get(scene.N("Heat")), 1.0f, Tolerance));
    scene.Advance(2.0, 0.0);
    REQUIRE(scene.EvaluateCurves());
    CHECK(scene.curves.Size() == 0);
}

// 준비한 뒤의 평가는 할당하지 않는다.
TEST(BlendEvaluation_Allocation) {
    EvaluationScene scene;
    REQUIRE(scene.AddClips() && scene.AddCurve(0, "Glow", 0.0f, 8.0f) &&
            scene.AddCurve(1, "Heat", 4.0f, 4.0f));
    scene.data.weightSpeed = 1.0f;
    for (const uint32 clip : {0u, 1u, 2u, 0u, 1u}) {
        REQUIRE(scene.AddSample(clip));
    }

    REQUIRE(scene.Begin());
    scene.failing.FailFromAttempt(1);
    for (uint32 frame = 0; frame < 200; ++frame) {
        scene.Advance(static_cast<double>(frame % 40) / 10.0, 1.0 / 60.0);
        scene.Evaluate();
        CHECK(scene.EvaluateCurves());
    }

    CHECK(scene.failing.Attempts() == 0);
}

} // namespace blend_evaluation_tests_file
} // namespace rocks::test
