#include "SkeletalMeshSlotLayers.h"

#include "SkinnedMeshNameText.h"

#include <Animation/BranchFilter.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/BoneMask.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <AnimationRuntime/Composition/AnimationSlotEvaluation.h>
#include <AnimationRuntime/Composition/AnimationSlotOptions.h>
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
void SwapChannels(PoseChannels& left, PoseChannels& right) noexcept {
    PoseChannels kept = Move(left);
    left = Move(right);
    right = Move(kept);
}

} // namespace skeletal_mesh_slot_layers

SkeletalMeshSlotLayers::SkeletalMeshSlotLayers(Allocator& allocator) noexcept
    : layers_(allocator), masks_(allocator), skeletonMask_(allocator), boneMarks_(allocator),
      maskBones_(allocator), layerRequired_(allocator), playbacks_(allocator), pose_(allocator),
      blended_(allocator), channels_(allocator), blendedChannels_(allocator),
      attributeBlender_(allocator), scratch_(allocator), blendScratch_(allocator) {
}

void SkeletalMeshSlotLayers::Invalidate() noexcept {
    meshGeneration_ = 0;
}

Result<void> SkeletalMeshSlotLayers::Prepare(const SkinnedMeshShared& mesh,
                                             Span<const AnimationSlotLayer> layers) noexcept {
    firstVisible_ = 0;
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
    boneMarks_.Clear();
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

        if (auto sized = boneMarks_.TryResize(layer.firstMask + boneCount); !sized) {
            return sized;
        }

        MapMaskWeightsToPose(mesh.skeletonBones, mesh.bones, skeletonMask_.View(),
                             masks_.View().Slice(layer.firstMask, boneCount));
        if (auto marked = MarkMaskBones(mesh, masks_.View().Slice(layer.firstMask, boneCount),
                                        boneMarks_.View().Slice(layer.firstMask, boneCount));
            !marked) {
            return marked;
        }

        hasMask = true;
        if (auto added = layers_.TryPushBack(layer); !added) {
            return added;
        }
    }

    return hasMask ? blended_.TryResize(boneCount) : Result<void>::Success();
}

Result<void> SkeletalMeshSlotLayers::MarkMaskBones(const SkinnedMeshShared& mesh,
                                                   Span<const BoneMaskWeight> mask,
                                                   Span<uint8> marks) noexcept {
    maskBones_.Clear();
    for (usize bone = 0; bone < mask.Size(); ++bone) {
        marks[bone] = 0;
        if (mask[bone].weight > 0.0f) {
            if (auto added = maskBones_.TryPushBack(static_cast<uint16>(bone)); !added) {
                return added;
            }
        }
    }

    // mesh 공간 가산과 가상 본은 조상과 대상의 변환을 읽는다.
    if (auto built = BuildBoneChains(mesh.bones, maskBones_.View(), layerRequired_); !built) {
        return built;
    }

    for (const uint16 bone : layerRequired_.Evaluate()) {
        marks[bone] = 1;
    }

    return Result<void>::Success();
}

bool SkeletalMeshSlotLayers::Covers(Name slot) const noexcept {
    for (const Layer& layer : layers_) {
        if (layer.slot == slot && !slot.IsNone()) {
            return true;
        }
    }

    return false;
}

Result<bool>
SkeletalMeshSlotLayers::SkipCovered(const AnimationCompositionPlayer& player) noexcept {
    ROCKS_ASSERT(meshGeneration_ != 0);
    firstVisible_ = 0;
    for (usize index = layers_.Size(); index > 0; --index) {
        const Layer& layer = layers_[index - 1];
        if (!layer.isWholeBody || layer.slot.IsNone()) {
            continue;
        }

        if (auto collected = player.CollectSlot(layer.slot, playbacks_); !collected) {
            return Result<bool>::Failure(collected.Error());
        }

        if (ComputeAnimationSlotWeights(playbacks_.View()).CoversSource()) {
            firstVisible_ = index - 1;
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> SkeletalMeshSlotLayers::Evaluate(const SkinnedMeshShared& mesh,
                                              const RequiredBones& required,
                                              const AnimationCompositionPlayer& player,
                                              const AnimationSlotOptions& options,
                                              Span<Transform3f> local,
                                              PoseChannels& channels) noexcept {
    ROCKS_ASSERT(meshGeneration_ == mesh.generation && local.Size() == mesh.bones.BoneCount());
    ROCKS_ASSERT(firstVisible_ < layers_.Size());
    for (const Layer& layer : layers_.View().Slice(firstVisible_, layers_.Size() - firstVisible_)) {
        if (layer.slot.IsNone()) {
            continue;
        }

        if (auto collected = player.CollectSlot(layer.slot, playbacks_); !collected) {
            return collected;
        }

        if (playbacks_.IsEmpty()) {
            continue;
        }

        // 가지 레이어는 가지의 본과 그 조상만 계산한다. 나머지 본은 앞 결과를 그대로 쓴다.
        if (!layer.isWholeBody) {
            const Span<const uint8> marks =
                boneMarks_.View().Slice(layer.firstMask, mesh.bones.BoneCount());
            if (auto kept = FilterRequiredBones(required, marks, layerRequired_); !kept) {
                return kept;
            }
        }

        const RequiredBones& needed = layer.isWholeBody ? required : layerRequired_;
        if (auto evaluated =
                EvaluateAnimationSlot(mesh.bones, needed, playbacks_.View(), options, local,
                                      channels, pose_.View(), channels_, scratch_);
            !evaluated) {
            return evaluated;
        }

        if (!layer.isWholeBody) {
            if (auto blended = BlendMasked(mesh, needed, layer, local, channels); !blended) {
                return blended;
            }

            continue;
        }

        for (const uint16 bone : required.Evaluate()) {
            local[bone] = pose_[bone];
        }

        skeletal_mesh_slot_layers::SwapChannels(channels, channels_);
    }

    return Result<void>::Success();
}

float BlendSlotRootMotion(const AnimationCompositionPlayer& player,
                          Span<const AnimationSlotPlayback> playbacks, float share,
                          RootMotionAccumulator& motion) noexcept {
    // 컴포지션의 움직임은 첫 트랙이 낸다.
    constexpr uint32 MotionTrack = 0;
    const AnimationSlotWeights weights = ComputeAnimationSlotWeights(playbacks);
    for (const AnimationSlotPlayback& playback : playbacks) {
        const float weight = share * weights.Of(playback);
        if (playback.track != MotionTrack || weight <= 0.0f) {
            continue;
        }

        if (const Optional<Transform3f> moved = player.RootMotion(playback.handle); moved) {
            motion.AccumulateWithBlend(*moved, weight);
        }
    }

    return weights.source;
}

Result<float> SkeletalMeshSlotLayers::BlendRootMotion(const AnimationCompositionPlayer& player,
                                                      RootMotionAccumulator& motion) noexcept {
    ROCKS_ASSERT(meshGeneration_ != 0);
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
        const float source =
            BlendSlotRootMotion(player, playbacks_.View(), remaining * rootWeight, motion);
        remaining *= (1.0f - rootWeight) + rootWeight * source;
    }

    return Result<float>::Success(remaining);
}

Result<void> SkeletalMeshSlotLayers::BlendMasked(const SkinnedMeshShared& mesh,
                                                 const RequiredBones& required, const Layer& layer,
                                                 Span<Transform3f> local,
                                                 PoseChannels& channels) noexcept {
    // UE FAnimNode_LayeredBoneBlend의 기본 설정이다: 회전과 scale은 local 공간에서 블렌드하고
    // 커브는 슬롯의 값이 덮는다.
    const Span<const BoneMaskWeight> mask =
        masks_.View().Slice(layer.firstMask, mesh.bones.BoneCount());
    const Span<const Transform3f> pose = pose_.View();
    float maxWeight = 0.0f;
    if (auto blended = BlendPosesPerBoneFilter(
            mesh.bones, local, Span<const Span<const Transform3f>>(&pose, 1), mask,
            PerBoneBlendFlags::None, required.Evaluate(), blended_.View(),
            Span<float>(&maxWeight, 1), blendScratch_);
        !blended) {
        return blended;
    }

    const CurveSet* slotCurves = &channels_.curves;
    if (auto blended = BlendCurvesPerBoneFilter(
            channels.curves, Span<const CurveSet* const>(&slotCurves, 1),
            Span<const float>(&maxWeight, 1), CurveBlendOption::Override, blendedChannels_.curves);
        !blended) {
        return blended;
    }

    // UE FAnimNode_LayeredBoneBlend의 CurvePoseSourceIndices다: 가지의 본에 연결한 커브는 슬롯의
    // 값만 쓴다. 슬롯에 없으면 앞 결과의 값도 남기지 않는다.
    for (const AnimationBoneCurve& linked : mesh.linkedCurves) {
        if (mask[linked.bone].weight > 0.0f && required.Contains(linked.bone) &&
            !channels_.curves.Contains(linked.curve)) {
            blendedChannels_.curves.Remove(linked.curve);
        }
    }

    if (auto blended = BlendMaskedAttributes(required, mask, channels.attributes); !blended) {
        return blended;
    }

    for (const uint16 bone : required.Evaluate()) {
        local[bone] = blended_[bone];
    }

    skeletal_mesh_slot_layers::SwapChannels(channels, blendedChannels_);
    return Result<void>::Success();
}

Result<void>
SkeletalMeshSlotLayers::BlendMaskedAttributes(const RequiredBones& required,
                                              Span<const BoneMaskWeight> mask,
                                              const AnimationAttributeSet& base) noexcept {
    // 줄인 목록 밖의 본에는 슬롯의 속성이 없다. 가중이 있어도 바탕의 것을 쓴다.
    const auto weightOfSlot = [&](uint16 bone) noexcept {
        return required.Contains(bone) ? math::Clamp(mask[bone].weight, 0.0f, 1.0f) : 0.0f;
    };
    const auto weightOfBase = [&](uint16 bone) noexcept { return 1.0f - weightOfSlot(bone); };
    attributeBlender_.Begin();
    if (auto added = attributeBlender_.TryAdd(base, weightOfBase); !added) {
        return added;
    }

    if (auto added = attributeBlender_.TryAdd(channels_.attributes, weightOfSlot); !added) {
        return added;
    }

    return attributeBlender_.TryFinish(
        [&](uint16 bone) noexcept {
            return AnimationAttributeBlender::CountedWeight(weightOfBase(bone)) +
                   AnimationAttributeBlender::CountedWeight(weightOfSlot(bone));
        },
        blendedChannels_.attributes);
}

} // namespace rocks
