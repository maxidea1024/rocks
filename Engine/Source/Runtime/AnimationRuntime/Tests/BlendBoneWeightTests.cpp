#include "BlendPlayerTestSupport.h"

#include <AnimationRuntime/Blend/AnimationBlendBoneEntries.h>
#include <AnimationRuntime/Blend/AnimationBlendEvaluation.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/PoseBlend.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AB5 시험이다(Docs/Design/AnimationBlend 5.2, 6.5, 8.2절): 본별 가중으로 섞기.
namespace rocks::test {
namespace blend_bone_weight_tests_file {

using namespace blend_player_fixture;

constexpr float Tolerance = 1.0e-4f;
constexpr uint16 Tip = 2;

Quat Yaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

bool SameRotation(const Quat& a, const Quat& b) noexcept {
    return Near(math::Abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w), 1.0f, 1.0e-6f);
}

// root → child → tip이다. 표본 0은 가만히 있고, 표본 1은 root가 1초 동안 80도 돈다. 가중은 1초에
// 전체 1씩, child의 항목은 childSpeed로 바뀐다(0이면 바로).
struct BoneWeightScene : BlendPlayerScene {
    explicit BoneWeightScene(float childSpeed = 0.0f) noexcept
        : BlendPlayerScene(3), out(allocator) {
        const FrameRate second = FrameRate::TryCreate(1, 1).Value();
        AnimationBlendBoneSpeed speed;
        speed.bone = N("child");
        speed.speed = childSpeed;
        data.weightSpeed = 1.0f;
        data.weightEaseInOut = false;
        ready = ready && AddClip(second, Root, Vec3::Zero(), Vec3::Zero()) &&
                AddClip(second, Root, Vec3::Zero(), Vec3(8.0f, 0.0f, 0.0f), Yaw(80.0f)) &&
                AddSample(0) && AddSample(1) && data.boneSpeeds.TryPushBack(speed);
    }

    bool Begin() noexcept {
        return Start() && out.TryResize(bones.BoneCount());
    }

    void Evaluate() noexcept {
        EvaluateAnimationBlend(bones, required, data, bindings.View(), player, false, out.View(),
                               scratch);
    }

    Quat MeshRotation(uint16 bone) const noexcept {
        Quat rotation = out[bone].rotation;
        for (int32 parent = bones.ParentIndex(bone); parent >= 0;
             parent = bones.ParentIndex(static_cast<uint32>(parent))) {
            rotation = out[static_cast<usize>(parent)].rotation * rotation;
        }

        return rotation;
    }

    Array<Transform3f> out;
};

// 본마다 자기 가중으로 섞은 결과가 BlendPosesByBone과 bit까지 같다.
TEST(BlendBoneWeights_MatchBlendPosesByBone) {
    BoneWeightScene scene(4.0f);
    // child와 tip도 움직인다.
    const FrameRate second = FrameRate::TryCreate(1, 1).Value();
    REQUIRE(
        scene.AddClip(second, Child, Vec3(1.0f, 2.0f, 3.0f), Vec3(4.0f, 9.0f, 2.0f),
                      Yaw(-120.0f)) &&
        scene.AddClip(second, Tip, Vec3(5.0f, 0.0f, 0.0f), Vec3(0.0f, 5.0f, 0.0f), Yaw(50.0f)) &&
        scene.AddSample(2) && scene.AddSample(3) && scene.Begin());
    const usize boneCount = scene.bones.BoneCount();
    usize most = 0;
    for (uint32 frame = 0; frame < 40; ++frame) {
        scene.Advance(static_cast<double>((frame / 5) % 4), 0.06);
        scene.Evaluate();
        const Span<const AnimationBlendSamplePlayback> samples = scene.player.Samples();
        most = math::Max(most, samples.Size());
        if (samples.Size() < 2) {
            continue;
        }

        Array<Transform3f> poses(scene.allocator);
        Array<float> weights(scene.allocator);
        Array<Span<const Transform3f>> poseViews(scene.allocator);
        Array<Span<const float>> weightViews(scene.allocator);
        REQUIRE(poses.TryResize(boneCount * samples.Size()) &&
                weights.TryResize(boneCount * samples.Size()));
        for (usize index = 0; index < samples.Size(); ++index) {
            const uint32 clip = scene.data.samples[samples[index].sample].clip;
            ClipPoseContext context;
            context.seconds = samples[index].travel.endSeconds;
            const usize first = index * boneCount;
            EvaluateClipPose(scene.bones, scene.bindings[clip],
                             scene.data.clips[clip].data->playback, scene.required, context,
                             poses.View().Slice(first, boneCount), scene.scratch.component.View());
            weights[first + Root] = samples[index].weight;
            weights[first + Child] = scene.player.BoneWeights(samples[index].sample)[0];
            weights[first + Tip] = weights[first + Child];
            REQUIRE(poseViews.TryPushBack(poses.View().Slice(first, boneCount)) &&
                    weightViews.TryPushBack(weights.View().Slice(first, boneCount)));
        }

        Array<Transform3f> expected(scene.allocator);
        REQUIRE(expected.TryResize(boneCount));
        BlendPosesByBone(poseViews.View(), weightViews.View(), scene.required.Evaluate(),
                         expected.View());
        for (usize bone = 0; bone < boneCount; ++bone) {
            CHECK(scene.out[bone].rotation == expected[bone].rotation &&
                  scene.out[bone].translation == expected[bone].translation &&
                  scene.out[bone].scale == expected[bone].scale);
        }
    }

    CHECK(most >= 3);
}

// 메시 공간: child는 자기 가중이 1인 표본의 메시 회전을 그대로 갖는다. root의 회전이 덜 섞여도
// 따라가지 않는다. 부모 기준으로 섞으면 root를 따라간다.
TEST(BlendBoneWeights_MeshSpace) {
    for (const bool meshSpace : {true, false}) {
        BoneWeightScene scene;
        scene.data.meshSpaceBoneBlend = meshSpace;
        REQUIRE(scene.Begin());
        scene.Advance(0.0, 0.5);
        scene.Advance(1.0, 0.25);
        REQUIRE(scene.player.Samples().Size() == 2 && scene.Of(1).weight == 0.25f &&
                scene.player.BoneWeights(1)[0] == 1.0f);
        scene.Evaluate();
        // 표본 1의 회전은 위치 0.75의 것이다.
        ClipPoseContext context;
        context.seconds = scene.Of(1).travel.endSeconds;
        Array<Transform3f> pose(scene.allocator);
        REQUIRE(pose.TryResize(scene.bones.BoneCount()));
        EvaluateClipPose(scene.bones, scene.bindings[1], scene.data.clips[1].data->playback,
                         scene.required, context, pose.View(), scene.scratch.component.View());
        const Quat root = scene.out[Root].rotation;
        CHECK(!SameRotation(root, pose[Root].rotation) && !SameRotation(root, Quat::Identity()));
        const Quat& expected = meshSpace ? pose[Root].rotation : root;
        CHECK(SameRotation(scene.MeshRotation(Child), expected) &&
              SameRotation(scene.MeshRotation(Tip), expected));
        // 이동은 부모 기준 그대로다.
        CHECK(Near(scene.out[Root].translation.x, 0.25f * 6.0f, Tolerance) &&
              Near(scene.out[Child].translation.y, 10.0f, Tolerance));
    }
}

// 본별 속도가 없으면 메시 공간 설정을 보지 않고, 메시 공간 가산 표본에도 쓰지 않는다.
TEST(BlendBoneWeights_MeshSpaceIsIgnored) {
    for (const bool additive : {false, true}) {
        Array<Transform3f>* results[2] = {};
        BoneWeightScene scenes[2];
        for (uint32 at = 0; at < 2; ++at) {
            BoneWeightScene& scene = scenes[at];
            scene.data.meshSpaceBoneBlend = at == 1;
            if (additive) {
                scene.data.additiveType = AdditiveType::MeshSpaceRotation;
                for (const uint32 clip : {0u, 1u}) {
                    scene.Clip(clip).additiveType = AdditiveType::MeshSpaceRotation;
                    scene.Clip(clip).additiveBasePose = AdditiveBasePose::RefPose;
                }
            } else {
                scene.data.boneSpeeds.Clear();
            }

            REQUIRE(scene.Begin());
            scene.Advance(0.0, 0.5);
            scene.Advance(1.0, 0.25);
            REQUIRE(scene.player.Samples().Size() == 2);
            scene.Evaluate();
            results[at] = &scene.out;
        }

        for (usize bone = 0; bone < results[0]->Size(); ++bone) {
            CHECK((*results[0])[bone].rotation == (*results[1])[bone].rotation);
        }
    }
}

// 전체 가중이 0이고 본별 가중만 남은 표본: 자세에는 들어가고 이벤트, root motion, 커브에는 들지
// 않는다.
TEST(BlendBoneWeights_ResidualSample) {
    BoneWeightScene scene(1.0f);
    scene.data.weightSpeed = 0.0f;
    scene.data.eventMode = AnimationBlendEventMode::AllSamples;
    scene.data.hasRootMotion = true;
    scene.Clip(0).rootMotion.enable = true;
    scene.Clip(1).rootMotion.enable = true;
    // 사라지는 쪽이 움직이는 클립이 되게 바꿔 놓는다.
    scene.data.samples[0].clip = 1;
    scene.data.samples[1].clip = 0;
    REQUIRE(scene.AddEvent(0, 0.3f) && scene.AddEvent(1, 0.3f) &&
            scene.AddCurve(1, "Glow", 5.0f, 5.0f) && scene.Begin());
    scene.Advance(0.0, 0.25);
    scene.Advance(1.0, 0.25);
    REQUIRE(scene.player.Samples().Size() == 2 && scene.Of(0).weight == 0.0f &&
            scene.player.BoneWeights(0)[0] == 0.75f && scene.Of(0).travel.Moved());

    Array<AnimationBlendEventHit> hits(scene.allocator);
    REQUIRE(ExtractAnimationBlendEvents(scene.data, scene.player.Samples(), hits));
    CHECK(hits.Size() == 1 && hits[0].clip == 0);
    REQUIRE(scene.RootMotion());
    CHECK(Near(scene.RootMotion()->translation.x, 0.0f, Tolerance));
    CurveSet curves(scene.allocator);
    REQUIRE(EvaluateAnimationBlendCurves(scene.data, scene.bindings.View(), scene.player, curves,
                                         scene.scratch));
    CHECK(curves.Size() == 0);

    // root는 새 표본 그대로고 child는 0.75만큼 남은 표본이다. 메시 공간에서 섞으면 드러난다.
    scene.data.meshSpaceBoneBlend = true;
    scene.Evaluate();
    CHECK(SameRotation(scene.out[Root].rotation, Quat::Identity()) &&
          !SameRotation(scene.MeshRotation(Child), Quat::Identity()));
}

// 메시가 바뀌어 다시 준비해도, 진행하며 섞어도 할당은 준비할 때뿐이다.
TEST(BlendBoneWeights_Allocation) {
    BoneWeightScene scene(1.0f);
    scene.data.meshSpaceBoneBlend = true;
    REQUIRE(scene.Begin());
    CHECK(scene.scratch.boneEntries.Size() == 3 &&
          scene.scratch.boneEntries[Root] == NoAnimationBlendBoneEntry &&
          scene.scratch.boneEntries[Tip] == 0);
    scene.failing.FailFromAttempt(1);
    for (uint32 frame = 0; frame < 60; ++frame) {
        scene.Advance(static_cast<double>((frame / 9) % 2), 1.0 / 60.0);
        scene.Evaluate();
    }

    CHECK(scene.failing.Attempts() == 0);
    scene.failing.DisableFailure();
    scene.data.boneSpeeds.Clear();
    REQUIRE(scene.scratch.Prepare(scene.data, scene.bones));
    CHECK(scene.scratch.boneEntries.IsEmpty());
}

} // namespace blend_bone_weight_tests_file
} // namespace rocks::test
