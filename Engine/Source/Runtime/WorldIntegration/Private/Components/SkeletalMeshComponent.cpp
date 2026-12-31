#include <Animation/AnimationClip.generated.h>
#include <AnimationRuntime/MorphTargetWeights.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "PoseUpdateRate.h"
#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshAttributeMotion.h"
#include "SkeletalMeshAttributeModes.h"
#include "SkeletalMeshBlendPlayback.h"
#include "SkeletalMeshBoneQuery.h"
#include "SkeletalMeshClothInstance.h"
#include "SkeletalMeshClothSources.h"
#include "SkeletalMeshDebugCurves.h"
#include "SkeletalMeshDebugPose.h"
#include "SkeletalMeshGivenPose.h"
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshInertialPose.h"
#include "SkeletalMeshPostProcess.h"
#include "SkeletalMeshPreviewBase.h"
#include "SkeletalMeshPreviewPose.h"
#include "SkeletalMeshShownPose.h"

namespace rocks {

SkeletalMeshComponent::SkeletalMeshComponent(Allocator& allocator) noexcept
    : SkinnedMeshComponent(allocator), clipEvent(allocator), animationStateChanged(allocator),
      animationCompositionChanged(allocator), allAnimationCompositionsEnded(allocator),
      scriptClipEvent(allocator), scriptAnimationCompositionChanged(allocator),
      scriptAnimationStateChanged(allocator), physicsTeleported(allocator),
      constraintBroken(allocator), animationGraph_(allocator), initialParameters_(allocator),
      postProcessGraph_(allocator), animationToPlay_(allocator), slotLayers_(allocator),
      currentClip_(allocator), clipBinding_(allocator), clipBindingReport_(allocator),
      clipLocal_(allocator), clipRequired_(allocator), clipExcludedBones_(allocator),
      clipExtraBones_(allocator), clipComponentBones_(allocator), clipEventHits_(allocator),
      blendEventHits_(allocator), clipEvents_(allocator), clipAllBones_(allocator),
      clipCurveValues_(allocator), clipChannels_(allocator), rootMotionSources_(allocator),
      previewSlotLayers_(allocator), morphOverrideNames_(allocator),
      morphOverrideValues_(allocator), previousMorphWeights_(allocator), bodies_(allocator),
      bodyBones_(allocator), bodyWeights_(allocator), bodySimulating_(allocator),
      bodyScales_(allocator), bodyInstanceSettings_(allocator), bodySceneMaterials_(allocator),
      bodyOverrideAssets_(allocator), bodyOverrideValues_(allocator),
      bodyOverrideStates_(allocator), bodyOverrideIndices_(allocator), constraints_(allocator),
      constraintValues_(allocator), boneBodies_(allocator), animationPose_(allocator),
      blendLocal_(allocator), blendWorld_(allocator), blendWorldReady_(allocator),
      perPolyBones_(allocator), perPolyMatrices_(allocator), perPolyVertices_(allocator),
      clothData_(allocator), boneTransformsFinalized_(allocator), followedBones_(allocator) {
    // UE SkeletalMeshComponent.cpp:449 SetGenerateOverlapEvents(false).
    generateOverlapEvents_ = false;
    // 천 항목 셋(UE ClothTickFunction·ClothEndTickFunction bCanEverTick — 13.3.3절·13.3.12절).
    DeclareTickFunction(ClothStartTickFunction);
    DeclareTickFunction(ClothPhysicsTickFunction);
    DeclareTickFunction(ClothEndTickFunction);
}

SkeletalMeshComponent::~SkeletalMeshComponent() noexcept = default;

Result<void>
SkeletalMeshComponent::SetAnimationToPlay(const SoftObjectRef<AnimationAsset>& animation) noexcept {
    if (auto valid = animation.Validate(); !valid) {
        return valid;
    }

    if (animationToPlay_ == animation) {
        return Result<void>::Success();
    }

    // 저장 값만 쓴다(지금 클립은 그대로다 — 38.10절).
    return TryStoreOnly(&SkeletalMeshComponent::AssignAnimationToPlay, animation);
}

Result<void> SkeletalMeshComponent::SetInitialPosition(float seconds) noexcept {
    if (!math::IsFinite(seconds)) {
        return component_checks::Invalid();
    }

    StoreOnly(&SkeletalMeshComponent::AssignInitialPosition, seconds);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetInitialPlayRate(float rate) noexcept {
    if (!math::IsFinite(rate)) {
        return component_checks::Invalid();
    }

    StoreOnly(&SkeletalMeshComponent::AssignInitialPlayRate, rate);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetGlobalAnimRateScale(float scale) noexcept {
    if (!component_checks::NonNegative(scale)) {
        return component_checks::Invalid();
    }

    ChangeField(&SkeletalMeshComponent::AssignGlobalAnimRateScale, scale);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetMorphTarget(Name target, float value,
                                                   bool removeZeroWeight) noexcept {
    if (target.IsNone() || !math::IsFinite(value)) {
        return component_checks::Invalid();
    }

    usize index = 0;
    while (index < morphOverrideNames_.Size() && morphOverrideNames_[index] != target) {
        ++index;
    }

    const bool found = index < morphOverrideNames_.Size();
    // UE :4011–4034: 0에 가까우면(removeZeroWeight) 목록에서 뺀다.
    if (removeZeroWeight && math::Abs(value) <= MorphOverrideZeroWeight) {
        if (found) {
            (void)morphOverrideNames_.TryRemoveAt(index);
            (void)morphOverrideValues_.TryRemoveAt(index);
        }

        return Result<void>::Success();
    }

    if (found) {
        morphOverrideValues_[index] = value;
        return Result<void>::Success();
    }

    // 두 배열 용량을 먼저 잡아 한쪽만 늘지 않게 한다.
    if (auto reserved = morphOverrideNames_.TryReserve(morphOverrideNames_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = morphOverrideValues_.TryReserve(morphOverrideValues_.Size() + 1);
        !reserved) {
        return reserved;
    }

    (void)morphOverrideNames_.TryPushBack(target);
    (void)morphOverrideValues_.TryPushBack(value);
    return Result<void>::Success();
}

float SkeletalMeshComponent::MorphTarget(Name target) const noexcept {
    for (usize index = 0; index < morphOverrideNames_.Size(); ++index) {
        if (morphOverrideNames_[index] == target) {
            return morphOverrideValues_[index];
        }
    }

    return 0.0f;
}

void SkeletalMeshComponent::ApplyMorphOverrides(Span<const Name> names, Span<const float> values,
                                                Span<const SkinnedMorphTarget> targets,
                                                Span<float> weights, float& maxWeight,
                                                bool& hasMaxWeight) noexcept {
    if (names.IsEmpty()) {
        return;
    }

    // 상한 CVar는 override가 있을 때만 읽는다.
    if (!hasMaxWeight) {
        maxWeight = MaxMorphBlendWeight();
        hasMaxWeight = true;
    }

    // UE AppendActiveMorphTargets: 하한 이하는 0, 아니면 ±상한으로 자른다.
    for (usize index = 0; index < names.Size(); ++index) {
        for (usize target = 0; target < targets.Size(); ++target) {
            if (targets[target].name != names[index]) {
                continue;
            }

            const float value = values[index];
            weights[target] = math::Abs(value) > MorphTargetMinBlendWeight
                                  ? math::Clamp(value, -maxWeight, maxWeight)
                                  : 0.0f;
        }
    }
}

bool SkeletalMeshComponent::RefreshMorphTargets() noexcept {
    const Span<float> weights = MutableMorphWeights();
    if (weights.IsEmpty()) {
        return false;
    }

    previousMorphWeights_.Clear();
    // 견줄 값을 남기지 못하면 달라진 것으로 본다(다시 보내는 것은 해가 없다).
    const bool kept = previousMorphWeights_.TryAppend(weights).IsOk();
    WriteMorphWeights(weights);
    bool changed = !kept;
    for (usize index = 0; !changed && index < weights.Size(); ++index) {
        changed = weights[index] != previousMorphWeights_[index];
    }

    // 렌더 장면은 skinning 프레임이 새것일 때만 pose와 가중치를 보낸다.
    if (changed) {
        MarkSkinningDirty();
    }

    return changed;
}

void SkeletalMeshComponent::ApplyMorphTargets(uint64 frame) noexcept {
    (void)RefreshMorphTargets();
    // 물리 섞기가 미룬 skinning은 end physics가 쓴다.
    if (!DefersSkinningRefresh() && (!HasSkinningFrame() || SkinningFrame() != frame)) {
        RefreshPendingSkinning(frame);
    }
}

void SkeletalMeshComponent::WriteMorphWeights(Span<float> weights) noexcept {
    // UE RefreshMorphTargets·ResetMorphTargetCurves: 0으로 하고 커브(CM7e)·override 순서로 덮는다.
    for (float& weight : weights) {
        weight = 0.0f;
    }

    const SkinnedMeshShared* shared = LoadedSkinnedMesh();
    if (shared == nullptr || DisablesMorphTarget() || NumLods() == 0) {
        return;
    }

    const SkinnedMeshLodInfo& lod = shared->lods[static_cast<usize>(RenderLod())];
    const Span<const SkinnedMorphTarget> targets = lod.morphTargets.View();
    if (targets.Size() != weights.Size()) {
        return;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (debugPose_) {
        WriteDebugMorphs(*shared, targets, weights);
        return;
    }
#endif

    float maxWeight = 0.0f;
    bool hasMaxWeight = false;
    // 커브 갈래(38.10절 CM7e2 — UE RefreshMorphTargets의 anim instance 커브): morph 커브인 target에
    // 같은 이름 커브 값. 그 위에 override를 덮는다.
    const Span<const bool> driven = lod.morphDriven.View();
    auto applyCurves = [&](const CurveSet& curves) noexcept {
        if (curves.Size() == 0 || driven.Size() != targets.Size()) {
            return;
        }

        if (!hasMaxWeight) {
            maxWeight = MaxMorphBlendWeight();
            hasMaxWeight = true;
        }

        ComputeMorphTargetWeights(curves, targets, driven, maxWeight, weights);
    };
    // follower는 자기 커브 대신 leader 커브다(자기 pose를 평가하지 않는다).
    const ObjectHandle leader = LeaderPoseComponent();
    if (leader.IsNull()) {
        applyCurves(ShownCurves());
    }

    // follower는 leader override가 먼저다(UE UpdateFollowerComponent :2486–2515). leader가
    // SkeletalMeshComponent가 아니면 그 갈래가 없다(UE Cast 실패와 같다).
    if (!leader.IsNull() && HasWorld()) {
        (void)GetWorld().With<SkeletalMeshComponent>(
            leader, [&](SkeletalMeshComponent& component) noexcept {
                // UE bPropagateCurvesToFollowers: leader 커브를 follower morph에 쓴다(38.10절
                // CM7e3 — follower는 자기 pose를 평가하지 않아 자기 커브가 없다).
                if (component.propagateCurvesToFollowers_) {
                    applyCurves(component.ShownCurves());
                }

                ApplyMorphOverrides(component.morphOverrideNames_.View(),
                                    component.morphOverrideValues_.View(), targets, weights,
                                    maxWeight, hasMaxWeight);
            });
    }

    ApplyMorphOverrides(morphOverrideNames_.View(), morphOverrideValues_.View(), targets, weights,
                        maxWeight, hasMaxWeight);
}

void SkeletalMeshComponent::OnTick(const TickContext& context) noexcept {
    // end physics 등록은 Tick 앞에서 다시 평가한다(UE TickComponent →
    // UpdateEndPhysicsTickRegisteredState — 9.5절 6). skinning 미룸 판정이 이 값을 본다.
    UpdateEndPhysicsRegistration();
    // 지난 프레임 end physics가 돌지 않았으면(pause·등록 해제) 미룬 마무리를 여기서 끝낸다.
    if (poseFinalizeDeferred_) {
        FinalizeDeferredPose();
    }

    poseFinalizeDeferred_ = endPhysicsRegistered_ && ShouldBlendPhysicsBones();
    BeginPoseStep(context.deltaSeconds);
    TickSkeletalPose(context);
    poseStep_ = PoseUpdateStep{};
    // 예측 LOD가 정해진 뒤 천 항목 등록을 판정한다(UE SMC:2045–2050 — 13.3.3절).
    UpdateClothTickRegistration();
    if (HasWorld() && !GetWorld().IsTickFunctionRegistered(Handle(), ClothStartTickFunction)) {
        UpdateClothWhenNotTicking(static_cast<float>(context.deltaSeconds));
    }

    ApplyMorphTargets(context.frameIndex);
    DrawPoseUpdateRate();
}

void SkeletalMeshComponent::TickSkeletalPose(const TickContext& context) noexcept {
    // AdvanceRootMotion이 먼저 진행한 시간은 거기서 더했다.
    if (!animationAdvance_.isAhead) {
        tickedSeconds_ += context.deltaSeconds;
    }

    holdsPose_ = false;
    SkinnedMeshComponent::OnTick(context);
    // 미루지 않은 Tick은 여기서 pose가 확정된다(UE PostAnimEvaluation → FinalizeAnimationUpdate —
    // follower·메시 없음은 내지 않는다, ClothSimulation 13.4.2절 1).
    if (LeaderPoseComponent().IsNull() && !poseFinalizeDeferred_ && !holdsPose_ &&
        LoadedSkinnedMesh() != nullptr) {
        BroadcastBoneTransformsFinalized();
    }
}

} // namespace rocks
