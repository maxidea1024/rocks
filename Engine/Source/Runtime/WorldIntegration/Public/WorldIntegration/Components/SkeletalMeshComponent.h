#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/AnimationMode.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

namespace rocks {

// 스켈레탈 메시를 애니메이션하는 컴포넌트다(UE USkeletalMeshComponent — Docs/Design/EngineRuntime
// 38장). SkinnedMeshComponent의 구체 타입이다. 애니메이션·물리 데이터 필드와 morph override
// (CM7d — 38.9절)를 둔다. 단일 클립 재생은 CM7e, 물리 필드 적용은 CR16이다.
//
// 사용 예:
//   auto mesh = world.AddComponent<SkeletalMeshComponent>(actor);
//   world.With<SkeletalMeshComponent>(mesh.Value(), [&](SkeletalMeshComponent& component) noexcept
//   {
//       return component.SetMorphTarget(smileName, 0.8f);   // 다음 Tick에 적용
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLDINTEGRATION_API SkeletalMeshComponent : public SkinnedMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    // 이 크기 이하 override는 removeZeroWeight면 뺀다(UE ZERO_ANIMWEIGHT_THRESH).
    static constexpr float MorphOverrideZeroWeight = 1.0e-5f;

    explicit SkeletalMeshComponent(Allocator& allocator) noexcept;

    // --- 애니메이션(38.9절 — 적용 CM7e) ---

    rocks::AnimationMode AnimationMode() const noexcept {
        return animationMode_;
    }

    void SetAnimationMode(rocks::AnimationMode mode) noexcept {
        Change(animationMode_, mode);
    }

    // 단일 클립 모드가 재생할 애니메이션이다(UE AnimationData.AnimToPlay).
    const SoftObjectRef<AnimationAsset>& AnimationToPlay() const noexcept {
        return animationToPlay_;
    }

    // 오류: 잘못된 soft 참조 값, 할당 실패(값 유지).
    Result<void> SetAnimationToPlay(const SoftObjectRef<AnimationAsset>& animation) noexcept;

    // 시작 값이다(UE bSavedLooping·bSavedPlaying — 지금 재생 상태가 아니다).
    bool Looping() const noexcept {
        return looping_;
    }

    void SetLooping(bool looping) noexcept {
        Change(looping_, looping);
    }

    bool Playing() const noexcept {
        return playing_;
    }

    void SetPlaying(bool playing) noexcept {
        Change(playing_, playing);
    }

    // 시작 위치(초)다. 오류: 비유한(길이로 자르기는 재생 시작 때 — UE ValidatePosition).
    float InitialPosition() const noexcept {
        return initialPosition_;
    }

    Result<void> SetInitialPosition(float seconds) noexcept;

    // 재생 속도다(음수는 거꾸로). 오류: 비유한.
    float PlayRate() const noexcept {
        return playRate_;
    }

    Result<void> SetPlayRate(float rate) noexcept;

    // 모든 애니메이션 속도 배율이다. 오류: 음수·비유한(Rocks 결정 — UE는 검증이 없다).
    float GlobalAnimRateScale() const noexcept {
        return globalAnimRateScale_;
    }

    Result<void> SetGlobalAnimRateScale(float scale) noexcept;

    bool PausesAnims() const noexcept {
        return pauseAnims_;
    }

    void SetPauseAnims(bool value) noexcept {
        Change(pauseAnims_, value);
    }

    bool EnablesAnimation() const noexcept {
        return enableAnimation_;
    }

    void SetEnableAnimation(bool value) noexcept {
        Change(enableAnimation_, value);
    }

    bool UsesRefPoseOnInitAnim() const noexcept {
        return useRefPoseOnInitAnim_;
    }

    void SetUseRefPoseOnInitAnim(bool value) noexcept {
        Change(useRefPoseOnInitAnim_, value);
    }

    bool AllowsAnimCurveEvaluation() const noexcept {
        return allowAnimCurveEvaluation_;
    }

    void SetAllowAnimCurveEvaluation(bool value) noexcept {
        Change(allowAnimCurveEvaluation_, value);
    }

    bool PropagatesCurvesToFollowers() const noexcept {
        return propagateCurvesToFollowers_;
    }

    void SetPropagateCurvesToFollowers(bool value) noexcept {
        Change(propagateCurvesToFollowers_, value);
    }

    bool SuppressesNotifyEventDispatch() const noexcept {
        return suppressNotifyEventDispatch_;
    }

    void SetSuppressNotifyEventDispatch(bool value) noexcept {
        Change(suppressNotifyEventDispatch_, value);
    }

    bool SkipsSkeletonUpdate() const noexcept {
        return noSkeletonUpdate_;
    }

    void SetNoSkeletonUpdate(bool value) noexcept {
        Change(noSkeletonUpdate_, value);
    }

    bool ForcesRefPose() const noexcept {
        return forceRefPose_;
    }

    void SetForceRefPose(bool value) noexcept {
        Change(forceRefPose_, value);
    }

    // --- 물리(38.9절 — 데이터만, 적용 CR16) ---

    rocks::KinematicBonesUpdateToPhysics KinematicBonesUpdateType() const noexcept {
        return kinematicBonesUpdateType_;
    }

    void SetKinematicBonesUpdateType(rocks::KinematicBonesUpdateToPhysics type) noexcept {
        Change(kinematicBonesUpdateType_, type);
    }

    rocks::PhysicsTransformUpdateMode PhysicsTransformUpdateMode() const noexcept {
        return physicsTransformUpdateMode_;
    }

    void SetPhysicsTransformUpdateMode(rocks::PhysicsTransformUpdateMode mode) noexcept {
        Change(physicsTransformUpdateMode_, mode);
    }

    bool UpdatesOverlapsOnAnimationFinalize() const noexcept {
        return updateOverlapsOnAnimationFinalize_;
    }

    void SetUpdateOverlapsOnAnimationFinalize(bool value) noexcept {
        Change(updateOverlapsOnAnimationFinalize_, value);
    }

    bool EnablesPhysicsOnDedicatedServer() const noexcept {
        return enablePhysicsOnDedicatedServer_;
    }

    void SetEnablePhysicsOnDedicatedServer(bool value) noexcept {
        Change(enablePhysicsOnDedicatedServer_, value);
    }

    bool UpdatesMeshWhenKinematic() const noexcept {
        return updateMeshWhenKinematic_;
    }

    void SetUpdateMeshWhenKinematic(bool value) noexcept {
        Change(updateMeshWhenKinematic_, value);
    }

    bool UpdatesJointsFromAnimation() const noexcept {
        return updateJointsFromAnimation_;
    }

    void SetUpdateJointsFromAnimation(bool value) noexcept {
        Change(updateJointsFromAnimation_, value);
    }

    bool DisablesRigidBodyAnimNode() const noexcept {
        return disableRigidBodyAnimNode_;
    }

    void SetDisableRigidBodyAnimNode(bool value) noexcept {
        Change(disableRigidBodyAnimNode_, value);
    }

    bool DisablesAnimDynamicsAnimNode() const noexcept {
        return disableAnimDynamicsAnimNode_;
    }

    void SetDisableAnimDynamicsAnimNode(bool value) noexcept {
        Change(disableAnimDynamicsAnimNode_, value);
    }

    bool DefersKinematicBoneUpdate() const noexcept {
        return deferKinematicBoneUpdate_;
    }

    void SetDeferKinematicBoneUpdate(bool value) noexcept {
        Change(deferKinematicBoneUpdate_, value);
    }

    bool EnablesPerPolyCollision() const noexcept {
        return enablePerPolyCollision_;
    }

    void SetEnablePerPolyCollision(bool value) noexcept {
        Change(enablePerPolyCollision_, value);
    }

    bool SkipsKinematicUpdateWhenInterpolating() const noexcept {
        return skipKinematicUpdateWhenInterpolating_;
    }

    void SetSkipKinematicUpdateWhenInterpolating(bool value) noexcept {
        Change(skipKinematicUpdateWhenInterpolating_, value);
    }

    bool SkipsBoundsUpdateWhenInterpolating() const noexcept {
        return skipBoundsUpdateWhenInterpolating_;
    }

    void SetSkipBoundsUpdateWhenInterpolating(bool value) noexcept {
        Change(skipBoundsUpdateWhenInterpolating_, value);
    }

    // --- morph override(38.9절 — UE SetMorphTarget) ---

    // 이름 target의 override 값을 넣거나 바꾼다. removeZeroWeight이고 |value| ≤
    // MorphOverrideZeroWeight면 뺀다. 적용은 다음 Tick(RefreshMorphTargets)이다. 오류: None 이름·
    // 비유한 값(InvalidArgument), 할당 실패(값 유지).
    // target은 메시를 읽은 Registry 이름 pool의 Name이어야 한다(본·소켓 Name API와 같은 계약 —
    // Name 비교는 pool을 구별하므로 다른 pool의 같은 원문은 어떤 target과도 맞지 않는다).
    //
    // 사용 예:
    //   (void)mesh.SetMorphTarget(blinkName, 1.0f);
    Result<void> SetMorphTarget(Name target, float value, bool removeZeroWeight = true) noexcept;

    // override 값이다(없으면 0 — UE GetMorphTarget).
    float MorphTarget(Name target) const noexcept;

    void ClearMorphTargets() noexcept {
        morphOverrideNames_.Clear();
        morphOverrideValues_.Clear();
    }

    usize NumMorphTargetOverrides() const noexcept {
        return morphOverrideNames_.Size();
    }

    // morph 가중치를 0으로 하고 override를 예측 LOD target에 쓴다(follower는 leader override 뒤
    // 자기 override — 38.9절). disableMorphTarget면 0으로 둔다.
    void RefreshMorphTargets() noexcept;

    // 기반 Tick(LOD·follower pose·skinning) 뒤 morph를 다시 쓴다(UE RefreshBoneTransforms 순서).
    void OnTick(const TickContext& context) noexcept override;

private:
    // names·values override를 weights(targets 순)에 쓴다. maxWeight는 처음 쓸 때 읽는다.
    static void ApplyMorphOverrides(Span<const Name> names, Span<const float> values,
                                    Span<const SkinnedMorphTarget> targets, Span<float> weights,
                                    float& maxWeight, bool& hasMaxWeight) noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "animationMode", Edit, Category = "Animation")
    rocks::AnimationMode animationMode_ = rocks::AnimationMode::AnimationBlueprint;
    ROCKS_PROPERTY(ReadOnly, Name = "animationToPlay", Edit, Category = "Animation")
    SoftObjectRef<AnimationAsset> animationToPlay_;
    ROCKS_PROPERTY(ReadOnly, Name = "looping", Edit, Category = "Animation")
    bool looping_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "playing", Edit, Category = "Animation")
    bool playing_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "initialPosition", Edit, Category = "Animation",
                   Units = "Seconds")
    float initialPosition_ = 0.0f;
    ROCKS_PROPERTY(ReadOnly, Name = "playRate", Edit, Advanced, Category = "Animation")
    float playRate_ = 1.0f;
    ROCKS_PROPERTY(ReadOnly, Name = "globalAnimRateScale", Edit, Advanced, Category = "Animation",
                   Min = 0, Help = "Speed scale of every animation on this mesh.")
    float globalAnimRateScale_ = 1.0f;
    ROCKS_PROPERTY(ReadOnly, Name = "pauseAnims", Edit, Advanced, Category = "Animation")
    bool pauseAnims_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "enableAnimation", Edit, Advanced, Category = "Animation",
                   Help = "Runs the built-in animation when the component ticks. Off means another "
                          "system poses the mesh.")
    bool enableAnimation_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "useRefPoseOnInitAnim", Edit, Advanced, Category = "Animation")
    bool useRefPoseOnInitAnim_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "allowAnimCurveEvaluation", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool allowAnimCurveEvaluation_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "propagateCurvesToFollowers", Edit,
                   Category = "Leader Pose Component")
    bool propagateCurvesToFollowers_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "suppressNotifyEventDispatch", Edit, Category = "Skeletal Mesh")
    bool suppressNotifyEventDispatch_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "noSkeletonUpdate", Edit, Advanced, Category = "Skeletal Mesh",
                   Help = "Skips ticking and bone refresh.")
    bool noSkeletonUpdate_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "forceRefPose")
    bool forceRefPose_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "kinematicBonesUpdateType", Edit, Advanced,
                   Category = "Skeletal Mesh")
    rocks::KinematicBonesUpdateToPhysics kinematicBonesUpdateType_ =
        rocks::KinematicBonesUpdateToPhysics::SkipSimulatingBones;
    ROCKS_PROPERTY(ReadOnly, Name = "physicsTransformUpdateMode", Edit, Category = "Physics")
    rocks::PhysicsTransformUpdateMode physicsTransformUpdateMode_ =
        rocks::PhysicsTransformUpdateMode::SimulationUpdatesComponentTransform;
    ROCKS_PROPERTY(ReadOnly, Name = "updateOverlapsOnAnimationFinalize", Edit, Advanced,
                   Category = "Physics")
    bool updateOverlapsOnAnimationFinalize_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "enablePhysicsOnDedicatedServer", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool enablePhysicsOnDedicatedServer_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "updateMeshWhenKinematic", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool updateMeshWhenKinematic_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "updateJointsFromAnimation", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool updateJointsFromAnimation_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "disableRigidBodyAnimNode", Edit, Category = "Physics")
    bool disableRigidBodyAnimNode_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "disableAnimDynamicsAnimNode", Edit, Category = "Physics")
    bool disableAnimDynamicsAnimNode_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "deferKinematicBoneUpdate", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool deferKinematicBoneUpdate_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "enablePerPolyCollision", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool enablePerPolyCollision_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "skipKinematicUpdateWhenInterpolating", Edit, Advanced,
                   Category = "Optimization")
    bool skipKinematicUpdateWhenInterpolating_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "skipBoundsUpdateWhenInterpolating", Edit, Advanced,
                   Category = "Optimization")
    bool skipBoundsUpdateWhenInterpolating_ = false;

    // morph override(UE transient MorphTargetCurves — 저장하지 않는다)다. 같은 순서의 이름·값이다.
    ROCKS_NATIVE() Array<Name> morphOverrideNames_;
    ROCKS_NATIVE() Array<float> morphOverrideValues_;
};

} // namespace rocks
