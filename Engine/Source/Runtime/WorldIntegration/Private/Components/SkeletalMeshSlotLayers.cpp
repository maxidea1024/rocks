#include "SkeletalMeshSlotLayers.h"

#include "SkinnedMeshNameText.h"

#include <Animation/BranchFilter.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/BoneMask.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <AnimationRuntime/Composition/AnimationSlotEvaluation.h>
#include <AnimationRuntime/Composition/AnimationSlotWeights.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PoseBlendPerBone.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <WorldIntegration/Components/AnimationSlotLayer.generated.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks {

namespace skeletal_mesh_slot_layers {

constexpr LogCategory LogSkeletalMeshSlotLayers{"WorldIntegration.SkeletalMeshSlotLayers"};

// 결과를 넘겨주고 밀려난 버퍼를 다음에 다시 쓰게 한다.
void SwapCurves(CurveSet& left, CurveSet& right) noexcept {
    CurveSet kept = Move(left);
    left = Move(right);
    right = Move(kept);
}

} // namespace skeletal_mesh_slot_layers

SkeletalMeshSlotLayers::SkeletalMeshSlotLayers(Allocator& allocator) noexcept
    : layers_(allocator), masks_(allocator), skeletonMask_(allocator), playbacks_(allocator),
      pose_(allocator), blended_(allocator), curves_(allocator), blendedCurves_(allocator),
      scratch_(allocator), blendScratch_(allocator) {
}

void SkeletalMeshSlotLayers::Invalidate() noexcept {
    meshGeneration_ = 0;
}

Result<void> SkeletalMeshSlotLayers::Prepare(const SkinnedMeshShared& mesh,
                                             Span<const AnimationSlotLayer> layers) noexcept {
    if (meshGeneration_ != mesh.generation) {
        meshGeneration_ = 0;
        if (auto built = Build(mesh, layers); !built) {
            return built;
        }

        meshGeneration_ = mesh.generation;
    }

    // DefaultSlot이라는 이름은 그 슬롯을 쓰는 첫 컴포지션과 함께 생길 수 있다. 그 전에는 덮을
    // 재생도 없다.
    if (usesDefault_ && layers_[0].slot.IsNone() && mesh.names != nullptr) {
        if (auto found = mesh.names->TryFind(DefaultAnimationSlotName); found) {
            layers_[0].slot = found.Value();
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletalMeshSlotLayers::Build(const SkinnedMeshShared& mesh,
                                           Span<const AnimationSlotLayer> layers) noexcept {
    layers_.Clear();
    masks_.Clear();
    usesDefault_ = layers.IsEmpty();
    const usize boneCount = mesh.bones.BoneCount();
    if (auto sized = pose_.TryResize(boneCount); !sized) {
        return sized;
    }

    if (usesDefault_) {
        return layers_.TryPushBack(Layer{});
    }

    bool hasMask = false;
    for (const AnimationSlotLayer& source : layers) {
        Layer layer;
        layer.slot = source.slot;
        layer.isWholeBody = source.branches.IsEmpty();
        if (layer.isWholeBody) {
            if (auto added = layers_.TryPushBack(layer); !added) {
                return added;
            }

            continue;
        }

        for (const BranchFilter& branch : source.branches) {
            if (mesh.skeletonBones.FindBone(branch.boneName) < 0) {
                Log::Warning(skeletal_mesh_slot_layers::LogSkeletalMeshSlotLayers,
                             "Animation slot layer {Layer} (slot {Slot}): skeleton {Skeleton} has "
                             "no bone {Bone}; the branch is ignored",
                             layers_.Size(), MeshNameText(mesh, layer.slot).View(), mesh.skeleton,
                             MeshNameText(mesh, branch.boneName).View());
            }
        }

        const Span<const BranchFilter> branches = source.branches.View();
        if (auto made = CreateBranchMaskWeights(mesh.skeletonBones,
                                                Span<const Span<const BranchFilter>>(&branches, 1),
                                                skeletonMask_);
            !made) {
            return made;
        }

        layer.firstMask = masks_.Size();
        if (auto sized = masks_.TryResize(layer.firstMask + boneCount); !sized) {
            return sized;
        }

        MapMaskWeightsToPose(mesh.skeletonBones, mesh.bones, skeletonMask_.View(),
                             masks_.View().Slice(layer.firstMask, boneCount));
        hasMask = true;
        if (auto added = layers_.TryPushBack(layer); !added) {
            return added;
        }
    }

    return hasMask ? blended_.TryResize(boneCount) : Result<void>::Success();
}

bool SkeletalMeshSlotLayers::Covers(Name slot) const noexcept {
    for (const Layer& layer : layers_) {
        if (layer.slot == slot && !slot.IsNone()) {
            return true;
        }
    }

    return false;
}

Result<void> SkeletalMeshSlotLayers::Evaluate(const SkinnedMeshShared& mesh,
                                              const RequiredBones& required,
                                              const AnimationCompositionPlayer& player,
                                              bool locksRoot, Span<Transform3f> local,
                                              CurveSet& curves) noexcept {
    ROCKS_ASSERT(meshGeneration_ == mesh.generation && local.Size() == mesh.bones.BoneCount());
    for (const Layer& layer : layers_) {
        if (layer.slot.IsNone()) {
            continue;
        }

        if (auto collected = player.CollectSlot(layer.slot, playbacks_); !collected) {
            return collected;
        }

        if (playbacks_.IsEmpty()) {
            continue;
        }

        if (auto evaluated =
                EvaluateAnimationSlot(mesh.bones, required, playbacks_.View(), locksRoot, local,
                                      curves, pose_.View(), curves_, scratch_);
            !evaluated) {
            return evaluated;
        }

        if (!layer.isWholeBody) {
            if (auto blended = BlendMasked(mesh, required, layer, local, curves); !blended) {
                return blended;
            }

            continue;
        }

        for (const uint16 bone : required.Evaluate()) {
            local[bone] = pose_[bone];
        }

        skeletal_mesh_slot_layers::SwapCurves(curves, curves_);
    }

    return Result<void>::Success();
}

Result<float> SkeletalMeshSlotLayers::BlendRootMotion(const AnimationCompositionPlayer& player,
                                                      RootMotionAccumulator& motion) noexcept {
    ROCKS_ASSERT(meshGeneration_ != 0);
    // 컴포지션의 움직임은 첫 트랙이 낸다.
    constexpr uint32 MotionTrack = 0;
    // 스켈레톤의 root 본은 메시의 첫 본이다.
    constexpr usize RootBone = 0;
    // 뒤의 레이어를 지나 결과에 남는 비율이다. 마지막 레이어부터 거슬러 간다.
    float remaining = 1.0f;
    for (usize index = layers_.Size(); index > 0; --index) {
        const Layer& layer = layers_[index - 1];
        if (layer.slot.IsNone()) {
            continue;
        }

        if (auto collected = player.CollectSlot(layer.slot, playbacks_); !collected) {
            return Result<float>::Failure(collected.Error());
        }

        if (playbacks_.IsEmpty()) {
            continue;
        }

        const float rootWeight =
            layer.isWholeBody ? 1.0f : masks_[layer.firstMask + RootBone].weight;
        const AnimationSlotWeights weights = ComputeAnimationSlotWeights(playbacks_.View());
        for (const AnimationSlotPlayback& playback : playbacks_) {
            const float share = remaining * rootWeight * weights.Of(playback);
            if (playback.track != MotionTrack || share <= 0.0f) {
                continue;
            }

            if (const Optional<Transform3f> moved = player.RootMotion(playback.handle); moved) {
                motion.AccumulateWithBlend(*moved, share);
            }
        }

        remaining *= (1.0f - rootWeight) + rootWeight * weights.source;
    }

    return Result<float>::Success(remaining);
}

Result<void> SkeletalMeshSlotLayers::BlendMasked(const SkinnedMeshShared& mesh,
                                                 const RequiredBones& required, const Layer& layer,
                                                 Span<Transform3f> local,
                                                 CurveSet& curves) noexcept {
    // UE FAnimNode_LayeredBoneBlend의 기본 설정이다: 회전과 scale은 local 공간에서 블렌드하고
    // 커브는 슬롯의 값이 덮는다.
    const Span<const Transform3f> pose = pose_.View();
    float maxWeight = 0.0f;
    if (auto blended = BlendPosesPerBoneFilter(
            mesh.bones, local, Span<const Span<const Transform3f>>(&pose, 1),
            masks_.View().Slice(layer.firstMask, mesh.bones.BoneCount()), PerBoneBlendFlags::None,
            required.Evaluate(), blended_.View(), Span<float>(&maxWeight, 1), blendScratch_);
        !blended) {
        return blended;
    }

    const CurveSet* slotCurves = &curves_;
    if (auto blended = BlendCurvesPerBoneFilter(curves, Span<const CurveSet* const>(&slotCurves, 1),
                                                Span<const float>(&maxWeight, 1),
                                                CurveBlendOption::Override, blendedCurves_);
        !blended) {
        return blended;
    }

    // UE FAnimNode_LayeredBoneBlend의 CurvePoseSourceIndices다: 가지의 본에 연결한 커브는 슬롯의
    // 값만 쓴다. 슬롯에 없으면 앞 결과의 값도 남기지 않는다.
    const Span<const BoneMaskWeight> mask =
        masks_.View().Slice(layer.firstMask, mesh.bones.BoneCount());
    for (const SkinnedMeshLinkedCurve& linked : mesh.linkedCurves) {
        if (mask[linked.bone].weight > 0.0f && required.Contains(linked.bone) &&
            !curves_.Contains(linked.curve)) {
            blendedCurves_.Remove(linked.curve);
        }
    }

    for (const uint16 bone : required.Evaluate()) {
        local[bone] = blended_[bone];
    }

    skeletal_mesh_slot_layers::SwapCurves(curves, blendedCurves_);
    return Result<void>::Success();
}

} // namespace rocks
