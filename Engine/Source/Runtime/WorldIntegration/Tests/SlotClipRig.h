#pragma once

#include "AnimationCompositionComponentRig.h"

#include <AnimationRuntime/Tests/CompositionClipTestSupport.h>
#include <Core/Move.h>
#include <TestSupport/MathTestSupport.h>

// 클립 하나를 슬롯에 재생하는 시험이 함께 쓰는 컴포넌트와 자료다(Docs/Design/AnimationComposition
// 6.10, 11.2절).
namespace rocks::test::composition_component_fixture {

using MutableSlotClip = SharedPtr<AnimationSlotClipShared>;

constexpr float SlotClipTolerance = 1.0e-4f;
constexpr float SlotClipLength = 2.0f;
// 클립의 에셋 번호다. 컴포지션(Attack, Wave)과 겹치지 않는다.
constexpr uint64 Point = 11;
constexpr uint64 Nod = 12;

struct ClipRig : Rig {
    // 내내 root x와 arm x인 2초짜리 클립이다. DefaultSlot과 UpperBody는 DefaultGroup, Mouth는 Face
    // 그룹이다.
    MutableSlotClip Clip(float rootX, float armX) noexcept {
        auto made = MutableSlotClip::TryMake(fixture.allocator, fixture.allocator);
        AnimationCompositionClip clip = composition_test::NewCompositionClip(fixture.allocator);
        if (!made || !clip.data) {
            return {};
        }

        AnimationClipData& data = composition_test::EditClip(clip);
        data.skeleton = SkeletonAsset;
        data.playLength = SlotClipLength;
        data.playback.sampleCount = 1;
        bool filled =
            data.skeletonReference.TryAppend(assets.skeleton.bones.referencePose.View()).IsOk();
        const float offsets[] = {rootX, armX};
        for (uint16 bone = 0; bone < 2; ++bone) {
            ClipPlaybackTrack track(fixture.allocator);
            filled = filled && track.translation.TryPushBack(Vec3(offsets[bone], 0.0f, 0.0f)) &&
                     track.rotation.TryPushBack(Quat::Identity()) &&
                     track.scale.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)) &&
                     data.playback.trackToBone.TryPushBack(bone) &&
                     data.playback.tracks.TryPushBack(Move(track));
        }

        AnimationSlotClipShared& shared = *made.Value();
        shared.skeleton = SkeletonAsset;
        shared.section = N("Default");
        filled = filled && shared.clips.TryPushBack(clip) &&
                 shared.slots.TryPushBack({N("DefaultSlot"), N("DefaultGroup")}) &&
                 shared.slots.TryPushBack({N("UpperBody"), N("DefaultGroup")}) &&
                 shared.slots.TryPushBack({N("Mouth"), N("Face")});
        return filled ? Move(made.Value()) : MutableSlotClip{};
    }

    ErrorCode ApplyClipError(uint64 id, const MutableSlotClip& clip) noexcept {
        ErrorCode error = ErrorCode::None;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.ApplyLoadedSlotClip(CompositionId(id), clip));
            return true;
        });
        return error;
    }

    bool ApplyClip(uint64 id, const MutableSlotClip& clip) noexcept {
        return clip && ApplyClipError(id, clip) == ErrorCode::None;
    }

    // 실패하면 null이고 lastError가 이유다.
    Handle PlayClip(uint64 id, StringView slot, const ClipInSlotOptions& options = {}) noexcept {
        SoftObjectRef<AnimationClip> reference(fixture.allocator);
        Handle handle;
        lastError = ErrorCode::OutOfMemory;
        if (id != 0 && !reference.TryAssign(CompositionId(id), {})) {
            return handle;
        }

        (void)With([&](SkeletalMeshComponent& c) noexcept {
            auto played = c.PlayClipInSlot(reference, slot.IsEmpty() ? Name{} : N(slot), options);
            lastError = ErrorOf(played);
            handle = played ? played.Value() : Handle{};
            return true;
        });
        return handle;
    }

    ErrorCode ClipError(uint64 id, StringView slot,
                        const ClipInSlotOptions& options = {}) noexcept {
        (void)PlayClip(id, slot, options);
        return lastError;
    }

    bool IsPose(float rootX, float armX) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            const Span<const Transform3f> pose = c.ComponentSpaceTransforms();
            return pose.Size() == 2 && Near(pose[0].translation.x, rootX, SlotClipTolerance) &&
                   Near(pose[1].translation.x, rootX + armX, SlotClipTolerance);
        });
    }
};

} // namespace rocks::test::composition_component_fixture
