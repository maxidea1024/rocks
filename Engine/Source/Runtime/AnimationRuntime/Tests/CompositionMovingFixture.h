#pragma once

#include "CompositionPlayerTestSupport.h"

#include <Animation/ClipSource.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

// root motion이 있는 재생기 시험이 함께 쓰는 준비 코드다(Docs/Design/AnimationComposition 8.3,
// 8.6절).
namespace rocks::test::composition_player_fixture {

// 본 하나가 2초 동안 X로 20cm를 일정하게 움직이는 클립을 재생한다.
struct MovingFixture : PlayerFixture {
    static constexpr float ClipLength = 2.0f;
    static constexpr float Speed = 10.0f;

    MovingFixture() noexcept {
        ready = ready && Build();
    }

    bool Build() noexcept {
        SkeletalMesh mesh(allocator);
        Skeleton skeleton(allocator);
        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = N("root");
            bone.parentIndex = NoParentBone;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(
                    Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One()))) {
                return false;
            }
        }

        PoseSkeleton bones(allocator);
        PoseSkeletonReport report(allocator);
        moving = Make("Body");
        if (!moving || !skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation) ||
            !BuildPoseSkeleton(mesh, skeleton, bones, report)) {
            return false;
        }

        SharedAnimationClip clip = NewCompositionClip(allocator);
        ClipPlaybackTrack keys(allocator);
        AnimationClipData& value = EditClip(clip);
        value.playLength = ClipLength;
        value.playback.sampleRate = FrameRate::TryCreate(1, 2).Value();
        value.playback.sampleCount = 2;
        value.rootMotion.enable = true;
        if (!keys.translation.TryPushBack(Vec3::Zero()) ||
            !keys.translation.TryPushBack(Vec3(Speed * ClipLength, 0.0f, 0.0f)) ||
            !keys.rotation.TryPushBack(Quat::Identity()) || !keys.scale.TryPushBack(Vec3::One()) ||
            !value.playback.trackToBone.TryPushBack(0) ||
            !value.playback.tracks.TryPushBack(Move(keys)) ||
            !value.skeletonReference.TryAppend(skeleton.bones.referencePose.View()) ||
            !moving->clips.TryPushBack(Move(clip))) {
            return false;
        }

        AnimationCompositionPlacedSegment segment;
        segment.loopCount = 1;
        segment.clipEndTime = ClipLength;
        segment.rate = 1.0;
        segment.length = static_cast<double>(ClipLength);
        AnimationCompositionTrack track(allocator);
        track.length = segment.length;
        moving->hasRootMotion = true;
        Array<SharedAnimationClipWarning> warnings(allocator);
        return track.segments.TryPushBack(segment) && moving->tracks.TryPushBack(Move(track)) &&
               BuildAnimationCompositionBinding(bones, *moving, *binding, warnings).IsOk();
    }

    // 처음부터 끝까지 pieces번으로 나눠 재생하며 움직인 거리다. stopAt이 0 이상이면 그 프레임
    // 앞에서 끊는다.
    float Distance(uint32 pieces, AnimationCompositionRootMotionScope scope,
                   int32 stopAt = -1) noexcept {
        const AnimationCompositionHandle handle = Play(moving);
        float distance = 0.0f;
        for (uint32 piece = 0; piece < pieces; ++piece) {
            if (stopAt == static_cast<int32>(piece)) {
                ready = player.Stop(handle).IsOk() && ready;
            }

            ready = Frame(
                        static_cast<double>(ClipLength) / static_cast<double>(pieces),
                        [](const AnimationCompositionEvent&) noexcept {}, scope) &&
                    ready;
            if (const Optional<Transform3f> moved = player.RootMotion(handle); moved) {
                distance += moved->translation.x;
            }
        }

        player.EndAll();
        return distance;
    }

    MutableData moving;
};

} // namespace rocks::test::composition_player_fixture
