#include "MotionWarpSettingsTestSupport.h"

#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Tests/CompositionClipTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MotionWarping/MotionWarpCompositionAnimation.h>
#include <TestSupport/MathTestSupport.h>

// 컴포지션 재생을 계산이 읽는 애니메이션으로 보이는 시험이다(Docs/Design/MotionWarping 4.2, 4.7절).
namespace rocks::motion_warp_test {
namespace composition_animation_tests_file {

using composition_test::EditClip;
using composition_test::NewCompositionClip;
using test::Near;

constexpr float Tolerance = 1.0e-3f;

bool NearPoint(const Vec3& left, const Vec3& right) noexcept {
    return Near(left.x, right.x, Tolerance) && Near(left.y, right.y, Tolerance) &&
           Near(left.z, right.z, Tolerance);
}

bool SameTurn(const Quat& left, const Quat& right) noexcept {
    return Near(math::Abs(Dot(left, right)), 1.0f, 1.0e-4f);
}

Quat Yaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

constexpr float ReferenceYaw = 90.0f;
constexpr Vec3 Reach(10.0f, 0.0f, 0.0f);

// 본은 root(기준 자세가 90도 돌아 있다)와 arm이다. 클립은 1초이고 root가 (100, 0, 0)만큼 가면서
// 90도 더 돈다.
struct AnimationScene {
    AnimationScene() noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), bones(allocator), data(allocator),
          binding(allocator), scratch(allocator) {
        isReady = names.Initialize(NamePoolConfig{}).IsOk() &&
                  AddBone("root", NoParentBone, Yaw(ReferenceYaw), Vec3::Zero()) &&
                  AddBone("arm", 0, Quat::Identity(), Reach) && AddClip();
    }

    bool AddBone(StringView text, int32 parent, const Quat& rotation, const Vec3& offset) noexcept {
        const auto name = names.TryIntern(text);
        const Quatd turn(rotation.x, rotation.y, rotation.z, rotation.w);
        const Vec3d place(offset.x, offset.y, offset.z);
        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = name ? name.Value() : Name{};
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(Transform(turn, place, Vec3d::One()))) {
                return false;
            }
        }

        return name && skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation);
    }

    bool AddClip() noexcept {
        clip = NewCompositionClip(allocator);
        if (!clip.data) {
            return false;
        }

        AnimationClipData& edited = EditClip(clip);
        edited.playLength = 1.0f;
        edited.playback.sampleRate = FrameRate::TryCreate(1, 1).Value();
        edited.playback.sampleCount = 2;
        edited.rootMotion.enable = true;
        ClipPlaybackTrack root(allocator);
        ClipPlaybackTrack arm(allocator);
        return edited.skeletonReference.TryAppend(skeleton.bones.referencePose.View()) &&
               root.translation.TryPushBack(Vec3::Zero()) &&
               root.translation.TryPushBack(Vec3(100.0f, 0.0f, 0.0f)) &&
               root.rotation.TryPushBack(Yaw(ReferenceYaw)) &&
               root.rotation.TryPushBack(Yaw(ReferenceYaw + 90.0f)) &&
               root.scale.TryPushBack(Vec3::One()) && arm.translation.TryPushBack(Reach) &&
               arm.rotation.TryPushBack(Quat::Identity()) && arm.scale.TryPushBack(Vec3::One()) &&
               edited.playback.trackToBone.TryPushBack(0) &&
               edited.playback.trackToBone.TryPushBack(1) &&
               edited.playback.tracks.TryPushBack(Move(root)) &&
               edited.playback.tracks.TryPushBack(Move(arm));
    }

    // 클립을 loops번 되풀이하는 컴포지션을 만들어 잇는다.
    bool Build(uint32 loops) noexcept {
        AnimationCompositionPlacedSegment segment;
        segment.clipEndTime = 1.0f;
        segment.loopCount = loops;
        segment.length = static_cast<double>(loops);
        AnimationCompositionTrack track(allocator);
        track.length = segment.length;
        track.additiveType = EditClip(clip).additiveType;
        data.length = static_cast<float>(loops);
        data.hasRootMotion = EditClip(clip).rootMotion.enable;
        PoseSkeletonReport poseReport(allocator);
        Array<SharedAnimationClipWarning> warnings(allocator);
        return track.segments.TryPushBack(segment) && data.clips.TryPushBack(clip) &&
               data.tracks.TryPushBack(Move(track)) &&
               BuildPoseSkeleton(mesh, skeleton, bones, poseReport) &&
               BuildAnimationCompositionBinding(bones, data, binding, warnings);
    }

    MotionWarpCompositionAnimation Animation(float motionEnd = 0.875f) noexcept {
        return MotionWarpCompositionAnimation(bones, data, binding, motionEnd, scratch);
    }

    Name N(StringView text) noexcept {
        const auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    SharedAnimationClip clip;
    AnimationCompositionData data;
    AnimationCompositionBinding binding;
    AnimationCompositionBoneScratch scratch;
    bool isReady = false;
};

// root의 변환은 기준 자세의 회전을 빼고, 본의 변환은 넣는다. 둘의 차이가 구간의 움직임과 맞는다.
TEST(MotionWarpCompositionAnimation_RootAndBones) {
    // 자세의 root를 고정하는 클립도 본은 움직인 root를 따라간다.
    for (const bool isLocked : {false, true}) {
        AnimationScene scene;
        REQUIRE(scene.isReady);
        EditClip(scene.clip).rootMotion.forceRootLock = isLocked;
        REQUIRE(scene.Build(1));
        const MotionWarpCompositionAnimation animation = scene.Animation();
        CHECK(animation.MotionEnd() == 0.875f);
        const Transform3f start = animation.RootTransform(0.0f);
        CHECK(NearPoint(start.translation, Vec3::Zero()) &&
              SameTurn(start.rotation, Quat::Identity()));
        for (const float time : {0.25f, 0.5f, 1.0f}) {
            const Transform3f root = animation.RootTransform(time);
            const Transform3f motion = animation.ExtractMotion(0.0f, time);
            CHECK(NearPoint(root.translation, motion.translation) &&
                  SameTurn(root.rotation, motion.rotation));
            CHECK(SameTurn(root.rotation, Yaw(90.0f * time)));
            // arm은 root 본에서 10만큼 앞이고, root 본은 기준 회전만큼 더 돌아 있다.
            const auto arm = animation.BoneTransform(scene.N("arm"), time);
            REQUIRE(arm);
            // 키 사이의 회전은 각도가 아니라 quaternion을 고르게 섞은 것이다.
            const Quat turned = root.rotation * Yaw(ReferenceYaw);
            const Vec3 expected = Vec3(100.0f * time, 0.0f, 0.0f) + turned.RotateVector(Reach);
            CHECK(NearPoint(arm->translation, expected) && SameTurn(arm->rotation, turned));
        }

        CHECK(!animation.BoneTransform(scene.N("tail"), 0.5f) &&
              !animation.BoneTransform(Name{}, 0.5f));
    }
}

// 가산 클립도 본은 메시가 따라가는 root에서 같은 자리에 있다. 가산 클립의 root는 기준 자세와의
// 차이라, 움직임이 기준 자세의 회전만큼 돌아 있다(UE ExtractRootMotionFromRange와 같다).
TEST(MotionWarpCompositionAnimation_AdditiveBones) {
    for (const bool isAdditive : {false, true}) {
        AnimationScene scene;
        REQUIRE(scene.isReady);
        if (isAdditive) {
            AnimationClipData& clip = EditClip(scene.clip);
            clip.additiveType = AdditiveType::LocalSpace;
            clip.additiveBasePose = AdditiveBasePose::RefPose;
        }

        REQUIRE(scene.Build(1));
        const MotionWarpCompositionAnimation animation = scene.Animation();
        for (const float time : {0.25f, 0.5f, 1.0f}) {
            const Transform3f motion = animation.ExtractMotion(0.0f, time);
            const Vec3 straight(100.0f * time, 0.0f, 0.0f);
            const Vec3 travel = isAdditive ? Yaw(ReferenceYaw).RotateVector(straight) : straight;
            CHECK(NearPoint(motion.translation, travel) &&
                  SameTurn(motion.rotation, Yaw(90.0f * time)));
            const auto arm = animation.BoneTransform(scene.N("arm"), time);
            REQUIRE(arm);
            const Transform3f inRoot = arm->RelativeToDiscardShear(animation.RootTransform(time));
            CHECK(NearPoint(inRoot.translation, Yaw(ReferenceYaw).RotateVector(Reach)) &&
                  SameTurn(inRoot.rotation, Yaw(ReferenceYaw)));
        }
    }
}

// 두 반복이 만나는 시간에는 앞 반복의 끝을 본다.
TEST(MotionWarpCompositionAnimation_LoopEdge) {
    AnimationScene scene;
    REQUIRE(scene.isReady && scene.Build(2));
    const MotionWarpCompositionAnimation animation = scene.Animation();
    CHECK(SameTurn(animation.RootTransform(1.0f).rotation, Yaw(90.0f)));
    CHECK(SameTurn(animation.RootTransform(1.5f).rotation, Yaw(45.0f)));
    CHECK(SameTurn(animation.ExtractMotion(0.5f, 1.5f).rotation, Yaw(90.0f)));
    const auto arm = animation.BoneTransform(scene.N("arm"), 1.0f);
    REQUIRE(arm);
    CHECK(NearPoint(arm->translation, Vec3(90.0f, 0.0f, 0.0f)));
}

// root motion이 꺼진 클립에서는 메시가 root를 따라가지 않는다. 트랙이 없으면 제자리다.
TEST(MotionWarpCompositionAnimation_NoRootMotion) {
    AnimationScene scene;
    REQUIRE(scene.isReady);
    EditClip(scene.clip).rootMotion.enable = false;
    REQUIRE(scene.Build(1));
    const MotionWarpCompositionAnimation animation = scene.Animation();
    CHECK(NearPoint(animation.RootTransform(0.5f).translation, Vec3::Zero()) &&
          SameTurn(animation.RootTransform(0.5f).rotation, Quat::Identity()));
    CHECK(NearPoint(animation.ExtractMotion(0.0f, 1.0f).translation, Vec3::Zero()));

    AnimationCompositionData empty(scene.allocator);
    const MotionWarpCompositionAnimation nothing(scene.bones, empty, scene.binding, 1.0f,
                                                 scene.scratch);
    CHECK(NearPoint(nothing.RootTransform(0.5f).translation, Vec3::Zero()));
}

} // namespace composition_animation_tests_file
} // namespace rocks::motion_warp_test
