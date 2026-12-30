#pragma once

#include "AnimationCompositionComponentRig.h"

#include <Animation/BranchFilter.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlacedSegment.h>
#include <AnimationRuntime/InertialOffset.h>
#include <AnimationRuntime/Tests/CompositionClipTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TestSupport/MathTestSupport.h>
#include <WorldIntegration/Components/AnimationSlotLayer.generated.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>

#include <Base/InitializerList.h>

// 컴포지션이 바꾼 pose를 보는 시험이 함께 쓰는 컴포넌트다(Docs/Design/AnimationComposition 7.2,
// 8.4절). 메시는 root와 arm(기준 이동 x = 10) 두 본이고 회전이 없어, component 공간의 arm x는 두
// 이동의 합이다.
namespace rocks::test::composition_component_fixture {

using composition_test::EditClip;
using composition_test::NewCompositionClip;
using mesh_fixture::ClipAsset;

constexpr float PoseTolerance = 1.0e-4f;
constexpr uint32 Root = 0;
constexpr uint32 Arm = 1;
// 기준 pose와, 0초에 멈춘 단일 클립의 arm 이동이다.
constexpr float ReferenceArm = 10.0f;
// MakeAnimatedClip의 morph 커브 값이다.
constexpr float ClipMorph = 0.75f;
constexpr double HalfBlend = 0.125;

// 관성 블렌드로 from에서 to로 바꾸고 seconds가 지난 값이다. speed는 바꾸기 전에 초당 변하던 양이다.
inline float Blended(float from, float to, float speed = 0.0f,
                     double seconds = HalfBlend) noexcept {
    const float sign = from < to ? -1.0f : 1.0f;
    return to + sign * EvaluateInertialOffset(math::Abs(from - to), speed * sign,
                                              static_cast<float>(seconds), BlendTime);
}

struct LayerSpec {
    StringView slot;
    StringView bone;
    int32 blendDepth = 0;
};

struct SlotRig : Rig {
    explicit SlotRig(WorldKind kind = WorldKind::Game, bool readsSettings = false) noexcept
        : Rig(kind, readsSettings) {
    }

    // slot 하나를 쓰는 2초짜리 컴포지션이다. pose는 내내 root x와 arm x다. morph가 0 이상이면 커브
    // m0에 그 값을 넣는다.
    MutableComposition Pose(StringView group, StringView slot, float rootX, float armX,
                            float morph = -1.0f) noexcept {
        MutableComposition made = Make(group);
        SharedAnimationClip clip = NewCompositionClip(fixture.allocator);
        AnimationClipData& data = EditClip(clip);
        data.skeleton = SkeletonAsset;
        data.playLength = CompositionLength;
        data.playback.sampleCount = 1;
        bool filled =
            made && data.skeletonReference.TryAppend(assets.skeleton.bones.referencePose.View());
        const float offsets[] = {rootX, armX};
        for (uint16 bone = 0; bone < 2; ++bone) {
            ClipPlaybackTrack track(fixture.allocator);
            filled = filled && track.translation.TryPushBack(Vec3(offsets[bone], 0.0f, 0.0f)) &&
                     track.rotation.TryPushBack(Quat::Identity()) &&
                     track.scale.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)) &&
                     data.playback.trackToBone.TryPushBack(bone) &&
                     data.playback.tracks.TryPushBack(Move(track));
        }

        if (morph >= 0.0f) {
            ClipCurve curve(fixture.allocator);
            curve.name = N("m0");
            filled = filled && curve.curve.TryAddKey(0.0f, morph) &&
                     data.playback.curves.TryPushBack(Move(curve));
        }

        AnimationCompositionPlacedSegment segment;
        segment.clipEndTime = CompositionLength;
        segment.length = CompositionLength;
        AnimationCompositionTrack track(fixture.allocator);
        track.slot = N(slot);
        track.length = CompositionLength;
        filled = filled && track.segments.TryPushBack(segment) &&
                 made->clips.TryPushBack(Move(clip)) && made->tracks.TryPushBack(Move(track));
        return filled ? Move(made) : MutableComposition{};
    }

    ErrorCode LayersError(std::initializer_list<LayerSpec> specs) noexcept {
        Array<AnimationSlotLayer> layers(fixture.allocator);
        for (const LayerSpec& spec : specs) {
            AnimationSlotLayer layer(fixture.allocator);
            layer.slot = spec.slot.IsEmpty() ? Name{} : N(spec.slot);
            if (!spec.bone.IsEmpty()) {
                BranchFilter branch;
                branch.boneName = N(spec.bone);
                branch.blendDepth = spec.blendDepth;
                if (!layer.branches.TryPushBack(branch)) {
                    return ErrorCode::OutOfMemory;
                }
            }

            if (!layers.TryPushBack(Move(layer))) {
                return ErrorCode::OutOfMemory;
            }
        }

        ErrorCode error = ErrorCode::None;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.SetSlotLayers(layers.View()));
            return true;
        });
        return error;
    }

    bool SetLayers(std::initializer_list<LayerSpec> specs) noexcept {
        return LayersError(specs) == ErrorCode::None;
    }

    // 스켈레톤에 커브 m0을 넣고 bone에 연결한 뒤 메시를 다시 넣는다.
    bool LinkMorph(StringView bone) noexcept {
        SkeletonCurveInfo curve(fixture.allocator);
        curve.name = N("m0");
        curve.isMorphTarget = true;
        return curve.linkedBones.TryPushBack(N(bone)) &&
               assets.skeleton.curves.TryPushBack(Move(curve)) && ApplyMesh(HeroAsset);
    }

    // component 공간의 pose가 root 이동과 arm의 local 이동으로 만든 값인지다.
    bool IsPose(float rootX, float armX) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            const Span<const Transform3f> pose = c.ComponentSpaceTransforms();
            return pose.Size() == 2 && Near(pose[Root].translation.x, rootX, PoseTolerance) &&
                   Near(pose[Arm].translation.x, rootX + armX, PoseTolerance);
        });
    }

    bool IsReference() noexcept {
        return IsPose(0.0f, ReferenceArm);
    }

    bool IsMorph(float weight) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.MorphWeights().Size() == 1 && Near(c.MorphWeights()[0], weight, PoseTolerance);
        });
    }

    // 움직이는 단일 클립을 seconds에 멈춰 둔다: arm x = 10 + 30 × seconds, m0 = 0.75.
    bool HoldClip(float seconds = 0.0f) noexcept {
        auto clip = mesh_fixture::MakeAnimatedClip(fixture.allocator, assets.skeleton, N("m0"));
        SoftObjectRef<AnimationAsset> reference(fixture.allocator);
        return clip && reference.TryAssign(ClipAsset, {}) &&
               With([&](SkeletalMeshComponent& c) noexcept {
                   const bool played = c.PlayAnimation(reference, false).IsOk() &&
                                       c.ApplyLoadedClip(ClipAsset, clip).IsOk();
                   c.Stop();
                   return played && c.SetPosition(seconds, false).IsOk();
               });
    }
};

} // namespace rocks::test::composition_component_fixture
