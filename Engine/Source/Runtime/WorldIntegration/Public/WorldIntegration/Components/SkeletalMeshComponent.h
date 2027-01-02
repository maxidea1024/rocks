#pragma once

#include <Animation/AnimationAttributeLookup.h>
#include <Animation/AnimationAttributeType.h>
#include <Animation/AnimationClip.h>
#include <Animation/AttributeRootMotion.h>
#include <Animation/Composition/AnimationCompositionHandle.h>
#include <Animation/RootMotionMode.h>
#include <AnimationGraph/AnimationDebugVisitor.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationStateChange.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/AnimationValueRef.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/Trace/AnimationPoseCaptureKey.h>
#include <AnimationRuntime/Attributes/AnimationAttributeValue.h>
#include <AnimationRuntime/Blend/AnimationBlendEventHit.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipBindingReport.h>
#include <AnimationRuntime/ClipEventHit.h>
#include <AnimationRuntime/Composition/AnimationCompositionLink.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlaySource.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSourceList.h>
#include <AnimationRuntime/PoseChannels.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothSimResult.h>
#include <Cloth/ClothTeleportMode.h>
#include <Core/Delegate.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/RandomStream.h>
#include <Core/Optional.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <PhysicsAssets/PhysicsAsset/ConstraintProfileValues.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SkinningMatrix.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/AnimationCompositionBlendOverride.h>
#include <WorldIntegration/Components/AnimationCompositionChange.h>
#include <WorldIntegration/Components/AnimationCompositionPlayOptions.h>
#include <WorldIntegration/Components/AnimationCompositionScriptStatus.h>
#include <WorldIntegration/Components/AnimationCompositionShared.h>
#include <WorldIntegration/Components/AnimationCompositionStatus.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>
#include <WorldIntegration/Components/AnimationLayerChoice.h>
#include <WorldIntegration/Components/AnimationLayerState.h>
#include <WorldIntegration/Components/AnimationSlotClipShared.h>
#include <WorldIntegration/Components/AnimationMode.h>
#include <WorldIntegration/Components/AnimationTickPrerequisites.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>
#include <WorldIntegration/Components/ClipEventPhase.h>
#include <WorldIntegration/Components/ClipInSlotOptions.h>
#include <WorldIntegration/Components/PoseUpdateRateParameters.h>
#include <WorldIntegration/Components/PoseUpdateStep.h>
#include <WorldIntegration/Components/SkeletalMeshAnimationAdvance.h>
#include <WorldIntegration/Components/SkeletalMeshAnimationDescription.h>
#include <WorldIntegration/Components/SkeletalMeshAnimationLine.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.h>
#include <WorldIntegration/Components/SkeletalMeshClipEventChannel.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.h>
#include <WorldIntegration/Components/PreviewBaseClipState.h>
#include <WorldIntegration/Components/PreviewBoneOffset.h>
#include <World/Movement/IRootMotionProvider.h>
#include <World/Physics/BodyForce.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/PhysicsBodyHandle.h>
#include <World/Physics/PhysicsConstraintHandle.h>
#include <World/Physics/TeleportMode.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

namespace rocks {

class AnimationAttributeBlendModeTable;
struct AnimationAttributeSettings;
class AnimationComposition;
class ClothSimulationInteractor;
class CollisionQuery;
class NamePool;
class PoseUpdateRate;
class SkeletalMeshAnimationCompositions;
class SkeletalMeshAnimationText;
class SkeletalMeshAttributeModes;
class SkeletalMeshAttributeMotion;
class SkeletalMeshBlendPlayback;
class SkeletalMeshClothInstance;
class SkeletalMeshGivenPose;
class SkeletalMeshGraphPlayback;
class SkeletalMeshInertialPose;
class SkeletalMeshShownPose;
struct AnimationCapturedPose;
struct AnimationGraphEvaluation;
struct AnimationGraphTrace;
struct AnimationBlendSamplePlayback;
struct AnimationBlendShared;
struct AnimationInertialRequest;
struct ClothEnvironmentBody;
struct SkeletalMeshAnimationSource;
struct SkeletalMeshBoneQuery;
struct ClothSimulationUpdate;
struct SkeletalMeshClothSources;
struct SkeletalMeshDebugCurves;
struct SkeletalMeshDebugPose;
struct SkeletalMeshPostProcess;
struct SkeletalMeshPreviewBase;
struct SkeletalMeshPreviewPose;

// 스켈레탈 메시를 애니메이션하는 컴포넌트다(UE USkeletalMeshComponent — Docs/Design/EngineRuntime
// 38장). SkinnedMeshComponent의 구체 타입이다. 애니메이션·물리 데이터 필드와 morph override
// (CM7d — 38.9절)를 둔다. 단일 클립 재생은 CM7e(38.10절), 물리 필드 적용은 CR16이다.
//
// 사용 예:
//   auto mesh = world.AddComponent<SkeletalMeshComponent>(actor);
//   world.With<SkeletalMeshComponent>(mesh.Value(), [&](SkeletalMeshComponent& component) noexcept
//   {
//       return component.SetMorphTarget(smileName, 0.8f);   // 다음 Tick에 적용
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Skeletal Mesh", Category = "Rendering")
class ROCKS_WORLDINTEGRATION_API SkeletalMeshComponent : public SkinnedMeshComponent,
                                                         public IRootMotionProvider {
    ROCKS_GENERATED_BODY()

public:
    // 이 크기 이하 override는 removeZeroWeight면 뺀다(UE ZERO_ANIMWEIGHT_THRESH).
    static constexpr float MorphOverrideZeroWeight = 1.0e-5f;
    // 필요 본을 아직 만들지 않았음을 뜻하는 LOD 표지다.
    static constexpr int32 NoClipRequiredLod = -1;
    // 이벤트 확률(triggerChance) 난수열 시작 값이다(결정적 — 컴포넌트마다 같다).
    static constexpr uint64 ClipEventRandomSeed = 0x534b4d4556454e54ull;
    // 한 번의 이벤트 발행에서 처리기가 부른 SetPosition 구간을 이어 내는 최대 차례 수다(처리기가
    // 서로 위치를 옮기며 끝없이 도는 것을 끊는다 — 넘으면 Warning 뒤 버린다).
    static constexpr uint32 MaxClipEventRounds = 8;
    // 천 시작 보조 Tick 항목 번호다(Docs/Design/ClothSimulation 13.2.3절 — UE ClothTickFunction).
    static constexpr uint8 ClothStartTickFunction = 0;
    // 천 물리 섞기 시작·기다림 합류 항목(PostPhysics)과 끝 합류 항목(PreRender) 번호다(13.2.3절 —
    // UE ClothTickFunction end physics 선행·DontCompleteUntil과 ClothEndTickFunction). 천 결과를
    // 보려는 Tick 항목은 TickFunctionHook(ClothPhysicsTickFunction)에 선행을 건다(기다림 켬).
    static constexpr uint8 ClothPhysicsTickFunction = 1;
    static constexpr uint8 ClothEndTickFunction = 2;
    // 천 Geometry·최대 거리 배율 상한이다(UE ClampMax 10000).
    static constexpr float MaxClothScale = 10000.0f;

    explicit SkeletalMeshComponent(Allocator& allocator) noexcept;
    // 천 인스턴스(비공개 타입)를 지운다.
    ~SkeletalMeshComponent() noexcept override;

    // 편집기가 Static으로 바꾼 자식은 뗀다(UE와 같다).
    bool CanHaveStaticMobility() const noexcept override {
        return false;
    }

    // --- 애니메이션(38.9절 — 적용 CM7e) ---

    rocks::AnimationMode AnimationMode() const noexcept {
        return animationMode_;
    }

    // 모드를 바꾼다(UE SetAnimationMode). enableAnimation 거짓이면 Warning 뒤 무동작이다. 같은
    // 모드면 무동작이고, 등록된 동안이면 앞 모드의 재생을 끝내고 새 모드의 것을 시작한다.
    void SetAnimationMode(rocks::AnimationMode mode) noexcept;

    // 단일 클립 모드가 재생할 애니메이션이다(UE AnimationData.AnimToPlay).
    const SoftObjectRef<AnimationAsset>& AnimationToPlay() const noexcept {
        return animationToPlay_;
    }

    // 오류: 잘못된 soft 참조 값, 할당 실패(값 유지).
    Result<void> SetAnimationToPlay(const SoftObjectRef<AnimationAsset>& animation) noexcept;

    // 시작 값이다(UE bSavedLooping·bSavedPlaying — 지금 재생 상태가 아니다. 38.10절).
    bool InitialLooping() const noexcept {
        return initialLooping_;
    }

    void SetInitialLooping(bool looping) noexcept {
        StoreOnly(&SkeletalMeshComponent::AssignInitialLooping, looping);
    }

    bool InitialPlaying() const noexcept {
        return initialPlaying_;
    }

    void SetInitialPlaying(bool playing) noexcept {
        StoreOnly(&SkeletalMeshComponent::AssignInitialPlaying, playing);
    }

    // 시작 위치다. 단위는 Position과 같다. 오류: 비유한(길이로 자르기는 재생 시작 때 — UE
    // ValidatePosition).
    float InitialPosition() const noexcept {
        return initialPosition_;
    }

    Result<void> SetInitialPosition(float seconds) noexcept;

    // 시작 재생 속도다(UE SavedPlayRate — 음수는 거꾸로). 오류: 비유한.
    float InitialPlayRate() const noexcept {
        return initialPlayRate_;
    }

    Result<void> SetInitialPlayRate(float rate) noexcept;

    // animationToPlay가 애니메이션 블렌드일 때의 시작 입력이다. 오류: 비유한.
    Vec2 InitialBlendInput() const noexcept {
        return initialBlendInput_;
    }

    Result<void> SetInitialBlendInput(Vec2 input) noexcept;

    // 모든 애니메이션 속도 배율이다. 오류: 음수·비유한(Rocks 결정 — UE는 검증이 없다).
    float GlobalAnimRateScale() const noexcept {
        return globalAnimRateScale_;
    }

    Result<void> SetGlobalAnimRateScale(float scale) noexcept;

    bool PausesAnims() const noexcept {
        return pauseAnims_;
    }

    void SetPauseAnims(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignPauseAnims, value);
    }

    bool EnablesAnimation() const noexcept {
        return enableAnimation_;
    }

    // 켜면 모드에 맞는 단일 노드나 애니메이션 그래프를 시작한다(이미 있으면 그대로). 꺼도 재생
    // 상태는 남고 Tick이 pose를 진행하지 않는다(UE SetEnableAnimation — 38.10절).
    void SetEnableAnimation(bool value) noexcept;

    bool UsesRefPoseOnInitAnim() const noexcept {
        return useRefPoseOnInitAnim_;
    }

    void SetUseRefPoseOnInitAnim(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignUseRefPoseOnInitAnim, value);
    }

    bool AllowsAnimCurveEvaluation() const noexcept {
        return allowAnimCurveEvaluation_;
    }

    void SetAllowAnimCurveEvaluation(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignAllowAnimCurveEvaluation, value);
    }

    bool PropagatesCurvesToFollowers() const noexcept {
        return propagateCurvesToFollowers_;
    }

    void SetPropagateCurvesToFollowers(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignPropagateCurvesToFollowers, value);
    }

    bool SuppressesNotifyEventDispatch() const noexcept {
        return suppressNotifyEventDispatch_;
    }

    void SetSuppressNotifyEventDispatch(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignSuppressNotifyEventDispatch, value);
    }

    bool SkipsSkeletonUpdate() const noexcept {
        return noSkeletonUpdate_;
    }

    void SetNoSkeletonUpdate(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignNoSkeletonUpdate, value);
    }

    bool ForcesRefPose() const noexcept {
        return forceRefPose_;
    }

    void SetForceRefPose(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignForceRefPose, value);
    }

    // --- 물리(38.9절 — 데이터만, 적용 CR16) ---

    rocks::KinematicBonesUpdateToPhysics KinematicBonesUpdateType() const noexcept {
        return kinematicBonesUpdateType_;
    }

    void SetKinematicBonesUpdateType(rocks::KinematicBonesUpdateToPhysics type) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignKinematicBonesUpdateType, type);
    }

    rocks::PhysicsTransformUpdateMode PhysicsTransformUpdateMode() const noexcept {
        return physicsTransformUpdateMode_;
    }

    void SetPhysicsTransformUpdateMode(rocks::PhysicsTransformUpdateMode mode) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignPhysicsTransformUpdateMode, mode);
    }

    bool UpdatesOverlapsOnAnimationFinalize() const noexcept {
        return updateOverlapsOnAnimationFinalize_;
    }

    void SetUpdateOverlapsOnAnimationFinalize(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignUpdateOverlapsOnAnimationFinalize, value);
    }

    bool EnablesPhysicsOnDedicatedServer() const noexcept {
        return enablePhysicsOnDedicatedServer_;
    }

    void SetEnablePhysicsOnDedicatedServer(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignEnablePhysicsOnDedicatedServer, value);
    }

    bool UpdatesMeshWhenKinematic() const noexcept {
        return updateMeshWhenKinematic_;
    }

    void SetUpdateMeshWhenKinematic(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignUpdateMeshWhenKinematic, value);
    }

    bool UpdatesJointsFromAnimation() const noexcept {
        return updateJointsFromAnimation_;
    }

    void SetUpdateJointsFromAnimation(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignUpdateJointsFromAnimation, value);
    }

    bool DisablesRigidBodyAnimNode() const noexcept {
        return disableRigidBodyAnimNode_;
    }

    void SetDisableRigidBodyAnimNode(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignDisableRigidBodyAnimNode, value);
    }

    bool DisablesAnimDynamicsAnimNode() const noexcept {
        return disableAnimDynamicsAnimNode_;
    }

    void SetDisableAnimDynamicsAnimNode(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignDisableAnimDynamicsAnimNode, value);
    }

    bool DefersKinematicBoneUpdate() const noexcept {
        return deferKinematicBoneUpdate_;
    }

    void SetDeferKinematicBoneUpdate(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignDeferKinematicBoneUpdate, value);
    }

    bool EnablesPerPolyCollision() const noexcept {
        return enablePerPolyCollision_;
    }

    // per-poly 충돌 모드를 바꾼다(UE bEnablePerPolyCollision — PhysicsModule 9.9.1절 PH9e2b2). 켜면
    // physics asset body 대신 메시 LOD 0 삼각형 body 하나를 만든다(메시 칸이 켜져 원천이 있어야
    // 한다). 재질 값을 다시 정하고 등록돼 있으면 물리 상태를 다시 만든다(실패는 Warning).
    //
    // 사용 예:
    //   mesh.SetEnablePerPolyCollision(true);   // 다음 trace가 메시 삼각형과 만난다
    void SetEnablePerPolyCollision(bool value) noexcept;

    // 화면 크기로 pose 계산의 간격을 정하는 값을 바꾼다(UE OnAnimUpdateRateParamsCreated,
    // Docs/Design/AnimationBudget 6.4절). enableUpdateRateOptimizations를 켠 동안 쓴다. 오류:
    // InvalidArgument(PoseUpdateRateParameters::IsValid가 거짓이다), OutOfMemory. 실패하면 있던
    // 값을 그대로 쓴다.
    Result<void> SetPoseUpdateRateParameters(const PoseUpdateRateParameters& parameters) noexcept;

    bool SkipsKinematicUpdateWhenInterpolating() const noexcept {
        return skipKinematicUpdateWhenInterpolating_;
    }

    void SetSkipKinematicUpdateWhenInterpolating(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignSkipKinematicUpdateWhenInterpolating, value);
    }

    bool SkipsBoundsUpdateWhenInterpolating() const noexcept {
        return skipBoundsUpdateWhenInterpolating_;
    }

    void SetSkipBoundsUpdateWhenInterpolating(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignSkipBoundsUpdateWhenInterpolating, value);
    }

    // --- 천(Docs/Design/ClothSimulation 4장·13.3절 — CX7b1b1) ---

    // 천 actor를 만들 수 있는지다(UE bAllowClothActors). 바꾼 값은 다음 RecreateClothingActors부터
    // 쓴다(UE와 같다). 진행 판정은 다음 주 Tick부터 본다.
    bool GetAllowClothActors() const noexcept {
        return allowClothActors_;
    }

    void SetAllowClothActors(bool allow) noexcept {
        StoreOnly(&SkeletalMeshComponent::AssignAllowClothActors, allow);
    }

    // 천 진행을 끈다(UE bDisableClothSimulation — 천 항목은 돌지만 진행하지 않는다).
    bool DisablesClothSimulation() const noexcept {
        return disableClothSimulation_;
    }

    void SetDisableClothSimulation(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignDisableClothSimulation, value);
    }

    // 주변 정적 충돌을 천 외부 충돌로 모은다(UE bCollideWithEnvironment — 모으기는 CX7c).
    bool CollidesWithEnvironment() const noexcept {
        return collideWithEnvironment_;
    }

    void SetCollideWithEnvironment(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignCollideWithEnvironment, value);
    }

    // 외부 충돌을 프레임마다 다시 모은다(UE bForceCollisionUpdate — CX7c).
    bool ForcesCollisionUpdate() const noexcept {
        return forceCollisionUpdate_;
    }

    void SetForceCollisionUpdate(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignForceCollisionUpdate, value);
    }

    // 컴포넌트 이동 속도를 천에 넘기는 비율이다(UE ClothVelocityScale, 0–1). 오류: 비유한·범위 밖
    // (InvalidArgument — 값 유지).
    float ClothVelocityScale() const noexcept {
        return clothVelocityScale_;
    }

    Result<void> SetClothVelocityScale(float scale) noexcept;

    // teleport 문턱을 넘으면 reset도 한다(UE bResetAfterTeleport).
    bool ResetsAfterTeleport() const noexcept {
        return resetAfterTeleport_;
    }

    void SetResetAfterTeleport(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignResetAfterTeleport, value);
    }

    // 렌더 섞기 무게다(UE ClothBlendWeight — 1 = 시뮬레이션만, 0 = skin만). 오류: 비유한.
    float ClothBlendWeight() const noexcept {
        return clothBlendWeight_;
    }

    Result<void> SetClothBlendWeight(float weight) noexcept;

    // 천 작업이 끝날 때까지 PostPhysics에서 기다린다(UE bWaitForParallelClothTask — CX7b2).
    bool WaitsForParallelClothTask() const noexcept {
        return waitForParallelClothTask_;
    }

    void SetWaitForParallelClothTask(bool value) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignWaitForParallelClothTask, value);
    }

    // 최대 거리 배율이다(UE ClothMaxDistanceScale — 저장하지 않는 실행 값, 0–MaxClothScale).
    // 오류: 비유한·범위 밖(InvalidArgument — 값 유지).
    float GetClothMaxDistanceScale() const noexcept {
        return clothMaxDistanceScale_;
    }

    Result<void> SetClothMaxDistanceScale(float scale) noexcept;

    // 천 메시·충돌에 곱하는 배율이다(UE ClothGeometryScale, 0–MaxClothScale — 천을 만들 때만
    // 읽는다). 오류: 비유한·범위 밖(InvalidArgument — 값 유지).
    float ClothGeometryScale() const noexcept {
        return clothGeometryScale_;
    }

    Result<void> SetClothGeometryScale(float scale) noexcept;

    // teleport 거리 문턱(cm, 0 이하 = 끔)·회전 문턱(도, 0 이하 = 끔)이다(UE
    // TeleportDistanceThreshold·TeleportRotationThreshold). 오류: 비유한(InvalidArgument).
    float GetTeleportDistanceThreshold() const noexcept {
        return teleportDistanceThreshold_;
    }

    Result<void> SetTeleportDistanceThreshold(float threshold) noexcept;

    float GetTeleportRotationThreshold() const noexcept {
        return teleportRotationThreshold_;
    }

    Result<void> SetTeleportRotationThreshold(float threshold) noexcept;

    // 다음 천 진행의 teleport 모드다(UE ClothTeleportMode — 저장하지 않는다). 아래 셋은 UE처럼
    // 높이지 않고 바로 쓴다(SMCP:4009–4022).
    //
    // 사용 예:
    //   mesh.ForceClothNextUpdateTeleportAndReset();   // 순간이동 뒤 천을 skin pose로
    ClothTeleportMode GetClothTeleportMode() const noexcept {
        return clothTeleportMode_;
    }

    void ForceClothNextUpdateTeleport() noexcept {
        clothTeleportMode_ = ClothTeleportMode::Teleport;
    }

    void ForceClothNextUpdateTeleportAndReset() noexcept {
        clothTeleportMode_ = ClothTeleportMode::TeleportAndReset;
    }

    void ResetClothTeleportMode() noexcept {
        clothTeleportMode_ = ClothTeleportMode::None;
    }

    // 다음 천 진행의 teleport 모드를 그대로 쓴다(UE 공개 칸 ClothTeleportMode 직접 쓰기 —
    // HardReset은 이 길로만 건다: 다음 진행이 solver를 지금 문맥으로 다시 만든다, 13.3.5절).
    void SetClothTeleportMode(ClothTeleportMode mode) noexcept {
        clothTeleportMode_ = mode;
    }

    // 천 진행을 멈춘다(UE SuspendClothingSimulation — 다음 등록 판정에서 천 항목이 빠진다).
    void SuspendClothingSimulation() noexcept {
        clothingSimulationSuspended_ = true;
    }

    // 다시 진행한다(UE ResumeClothingSimulation — 멈춘 동안 움직인 만큼 teleport).
    void ResumeClothingSimulation() noexcept {
        clothingSimulationSuspended_ = false;
        ForceClothNextUpdateTeleport();
    }

    bool IsClothingSimulationSuspended() const noexcept {
        return clothingSimulationSuspended_;
    }

    // 메시 사본의 어느 쿠킹 LOD에든 천 섹션이 있다(UE HasActiveClothingAssets — 13.3.3절).
    bool HasActiveClothing() const noexcept;

    // 그 쿠킹 LOD에 천 섹션이 있다(UE HasActiveClothingAssetsForLOD). 범위 밖 LOD는 거짓이다.
    bool HasActiveClothingForLod(int32 lod) const noexcept;

    // 천을 진행할 수 있다(UE CanSimulateClothing): 메시 사본 ∧ allowClothActors ∧ CVar
    // physics.cloth.enabled ∧ LOD 문턱(physics.cloth.lod_threshold < 0 ∨ 0 ≤ RenderLod ≤ 문턱) ∧
    // HasActiveClothing.
    bool CanSimulateClothing() const noexcept;

    // 이번 프레임 천 항목을 돌린다(UE ShouldRunClothTick): 멈추지 않음 ∧ CanSimulateClothing ∧
    // HasActiveClothingForLod(RenderLod).
    bool ShouldRunClothTick() const noexcept;

    // 앞 천 판정의 루트 본 월드 행렬이다(UE PrevRootBoneMatrix — 등록·래그돌 만들기·teleport 판정이
    // 갱신한다).
    const Mat4d& PreviousRootBoneMatrix() const noexcept {
        return prevRootBoneMatrix_;
    }

    // 지금 루트 본(메시 본 0) 월드 행렬이다(UE GetBoneMatrix(0) — 컴포넌트 공간 루트 × 컴포넌트
    // → 월드, scale 포함). 본이 없으면 컴포넌트 월드 행렬이다.
    Mat4d RootBoneWorldMatrix() const noexcept;

    // 천 인스턴스를 지우고 다시 만든다(UE RecreateClothingActors — 13.3.5절). 등록된 컴포넌트가
    // 물리 장면이 있는 World(Editor World 제외 — Preview는 된다)에 있고 allowClothActors ∧ CVar
    // physics.cloth.enabled이고 메시에 쓰이는 천이 있을 때만 만든다(아니면 지우기만 하고 성공이다).
    // 만든 직후 결과는 비어 있고 첫 천 진행 뒤에 생긴다(13.3.5절 8). 등록·메시 교체는 이 함수를
    // 스스로 부른다.
    //
    // 사용 예:
    //   mesh.SetAllowClothActors(true);
    //   if (auto made = mesh.RecreateClothingActors(); !made) { ... }
    //
    // 오류: 천 더하기 실패(InvalidArgument·OutOfMemory — 인스턴스 없는 상태로 남는다, CXD31).
    Result<void> RecreateClothingActors() noexcept;

    // 천 인스턴스가 있는지다(UE ClothingSimulationInstances가 비지 않음).
    bool HasClothingSimulation() const noexcept {
        return clothInstance_.Get() != nullptr;
    }

    // 천 시뮬레이션 interactor다(UE GetClothingSimulationInteractor — Docs/Design/ClothSimulation
    // 13.6.8절, 게임 스레드). 천 인스턴스가 없으면 null이다. clothingDataName이 있으면 그 이름
    // 천(ClothingData::name)이 인스턴스에 있을 때만 interactor이고 아니면 null이다. 쌓은 명령은
    // 다음 천 진행 전 동기화(진행하는 LOD일 때)에서 한다.
    //
    // 사용 예(망토 천만 바람을 세게 — capeName은 천 데이터 이름 Name이다):
    //   if (ClothSimulationInteractor* simulation = mesh.GetClothingSimulationInteractor()) {
    //       if (ClothInteractor* cape = simulation->GetClothingInteractor(capeName)) {
    //           if (auto set = cape->SetAerodynamics(0.07f, 0.035f, Vec3d(800.0, 0.0, 0.0)); !set)
    //           {
    //               ...  // 유한하지 않은 값
    //           }
    //       }
    //   }
    //
    // 수명: 포인터는 천 인스턴스를 지울 때(RecreateClothingActors·ReleaseAllClothingResources·메시
    // 교체·등록 해제)까지 유효하다.
    ClothSimulationInteractor*
    GetClothingSimulationInteractor(Name clothingDataName = Name()) noexcept;

    // 지금 천 결과다(메시 천 데이터 번호 순 — UE GetCurrentClothingData_GameThread, 13.3.8절).
    // 결과가 없는 천은 positions가 빈다. waitForParallelClothTask와 CVar
    // physics.cloth.wait_for_task가 모두 꺼져 있으면 Warning을 내고 waitForParallelClothTask를
    // 켠 뒤 빈 span이다(다음 호출부터 결과 — UE와 같다). 천 인스턴스가 없어도 빈 span이다.
    // span은 다음 천 진행·메시 교체·RecreateClothingActors까지 유효하다.
    Span<const ClothSimResult> GetCurrentClothingData() noexcept;

    // 천 dataIndex 입자 vertex의 시뮬레이션 위치(기준 본 공간, cm)를 out에 쓴다(UE
    // GetClothSimulatedPosition_GameThread — UE는 asset GUID, Rocks는 천 데이터 번호).
    // GetCurrentClothingData 결과로 읽는다. 메시가 없거나 결과가 없거나 범위 밖이면 거짓이다.
    bool GetClothSimulatedPosition(uint32 dataIndex, uint32 vertex, Vec3& out) noexcept;

    // 진행 중인 천 작업이 있으면 끝날 때까지 기다려 결과를 되돌린다(UE
    // WaitForExistingParallelClothSimulation_GameThread — 13.3.12절). 게임 스레드에서 부른다. 천
    // 작업은 0번(또는 물리 섞기면 1번) 항목이 시작하고 1번(기다림 켬)·2번 항목이 합류한다. 그
    // 사이에 결과가 필요하면 이 함수를 먼저 부른다.
    //
    // 사용 예(LateUpdate에서 이번 프레임 천 결과 읽기):
    //   mesh.WaitForExistingParallelClothSimulation();
    //   Vec3 position;
    //   mesh.GetClothSimulatedPosition(0, vertex, position);
    void WaitForExistingParallelClothSimulation() noexcept;

    // --- leader pose 천·렌더 값(Docs/Design/ClothSimulation 13.5절 — CX7d) ---

    // 천을 leader pose 컴포넌트의 천에 묶는다(UE BindClothToLeaderPoseComponent). leader가
    // SkeletalMeshComponent이고 메시 에셋이 같고 둘 다 천 인스턴스가 있을 때만 묶는다: 자기 천
    // 진행을 끄고(SetDisableClothSimulation(true)) 렌더 값은 leader 결과를 쓴다. 조건이 안 맞으면
    // 아무것도 하지 않는다(진단 없음 — UE와 같다).
    //
    // 사용 예(같은 천 옷을 입은 겹침 메시가 몸 메시의 천을 그대로 따라가게):
    //   follower.SetLeaderPoseComponent(body);
    //   follower.BindClothToLeaderPoseComponent();
    void BindClothToLeaderPoseComponent() noexcept;
    // 묶음을 푼다(UE UnbindClothFromLeaderPoseComponent). leader가 SkeletalMeshComponent이고 묶여
    // 있을 때만 한다: 천 인스턴스가 있으면 천 진행을 다시 켜고 묶음을 지운다.
    // restoreSimulationSpace는 UE 5.8처럼 받기만 한다(읽지 않는다).
    void UnbindClothFromLeaderPoseComponent(bool restoreSimulationSpace = true) noexcept;
    // 천이 leader에 묶여 있는지다(UE IsClothBoundToLeaderComponent). leader를 떼거나 바꿔도
    // 그대로다.
    bool IsClothBoundToLeaderComponent() const noexcept {
        return bindClothToLeader_;
    }

    // 렌더에 넘길 천 값을 out에 채운다(UE GetUpdateClothSimulationData_AnyThread — 13.5.4절, 게임
    // 스레드). 묶인 follower는 leader 결과·자기 섞기 무게, 묶이지 않고 진행이 켜진 컴포넌트는 자기
    // 결과·섞기 무게다. 그 밖이거나 결과가 없거나 결과 주인에 천 인스턴스가 없으면(천을 지움, 천
    // 없는 메시) results가 비고 blendWeight는 0이다.
    // componentToWorld는 늘 컴포넌트 → 월드(scale 포함)다. out의 이전 내용은 지운다.
    // 오류: 할당 실패(OutOfMemory — results를 비우고 blendWeight 0).
    //
    // 사용 예:
    //   ClothSimulationUpdate update(allocator);
    //   if (auto filled = mesh.GetUpdateClothSimulationData(update); !filled) {
    //       return filled.Error();
    //   }
    Result<void> GetUpdateClothSimulationData(ClothSimulationUpdate& out) noexcept;

    // --- 천 충돌 원천(Docs/Design/ClothSimulation 13.4.3절) ---

    // source 컴포넌트 physics asset의 구·캡슐·테이퍼드 캡슐을 이 천의 외부 충돌로 쓴다(UE
    // AddClothCollisionSource). physicsAsset은 로드 사본이다: source 자기 것은
    // source.PhysicsAssetSource(), 다른 physics asset은 에셋 범위에서 AcquirePhysicsAssetShared로
    // 얻는다. 천 시작 항목이 source 주 Tick 뒤에 돌고(자기 자신이면 이미 그렇다), source의 pose
    // 확정마다 다음 천 진행 전에 형상을 다시 모은다. 같은 (source, physicsAsset)이 이미 있으면
    // 아무것도 하지 않는다. 원천이 사라지면 그 항목은 건너뛰고 다음 Remove가 정리한다.
    //
    // 오류: World 밖, source가 이 World의 SkeletalMeshComponent가 아님, physicsAsset null
    // (InvalidArgument — 상태 그대로), 할당 실패.
    //
    // 사용 예(몸 메시를 옷 천의 충돌 원천으로):
    //   SharedPtr<const PhysicsAssetShared> bodyPhysics = ...;   // 몸의 PhysicsAssetSource()
    //   world.With<SkeletalMeshComponent>(coat, [&](SkeletalMeshComponent& c) noexcept {
    //       return c.AddClothCollisionSource(body, bodyPhysics);
    //   });
    Result<void> AddClothCollisionSource(ObjectHandle source,
                                         SharedPtr<const PhysicsAssetShared> physicsAsset) noexcept;

    // source의 모든 원천 항목과 원천이 사라진 항목을 지운다(UE RemoveClothCollisionSources).
    // source 항목을 지웠으면 선행을 뗀다. null이면 아무것도 하지 않는다.
    void RemoveClothCollisionSources(ObjectHandle source) noexcept;

    // (source, physicsAsset) 항목과 원천이 사라진 항목을 지운다(UE RemoveClothCollisionSource).
    // source를 쓰는 항목이 남지 않으면 선행을 뗀다. 둘 중 하나가 null이면 아무것도 하지 않는다.
    void
    RemoveClothCollisionSource(ObjectHandle source,
                               const SharedPtr<const PhysicsAssetShared>& physicsAsset) noexcept;

    // 모든 원천 항목과 그 선행을 지운다(UE ResetClothCollisionSources).
    void ResetClothCollisionSources() noexcept;

    // 원천 항목 수다(원천이 사라진 항목 포함 — 다음 Remove까지, Rocks 조회).
    usize ClothCollisionSourceCount() const noexcept;

    // 지금 천 외부 충돌 목록이다(외부 충돌 공간 — 13.4.5절, Rocks 진단 조회). 천 인스턴스가
    // 없으면 null이다. 다음 천 진행 전 다시 모으기·RecreateClothingActors까지 유효하다.
    const ClothCollisionData* GetClothExternalCollisions() const noexcept;

    // --- pose 확정 알림(13.4.2절 — UE OnBoneTransformsFinalized) ---

    // pose가 확정될 때마다 delegate를 부른다: 마무리를 미루지 않은 Tick의 pose·skinning 뒤, 물리
    // 섞기면 미룬 마무리(end physics)의 skinning 뒤. leader pose follower는 부르지 않는다(UE
    // follower는 FinalizeBoneTransform을 부르지 않는다). 게임 스레드, 이 컴포넌트를 빌린 채로
    // 부르므로 delegate 안에서 이 컴포넌트를 빌리거나 파괴하지 않는다.
    //
    // 오류: 빈 delegate(InvalidArgument), 할당 실패.
    //
    // 사용 예:
    //   auto handle = mesh.RegisterOnBoneTransformsFinalized(
    //       Delegate<void()>::CreateWeakLambda(state, [raw]() noexcept { raw->dirty = true; }));
    Result<DelegateHandle> RegisterOnBoneTransformsFinalized(Delegate<void()>&& delegate) noexcept;

    // Register가 준 handle을 지운다. 없으면 거짓이다.
    bool UnregisterOnBoneTransformsFinalized(DelegateHandle handle) noexcept;

    // 메시 bounds(기반)에 천 인스턴스 bounds를 더한다(UE CalcBounds·AddClothingBounds —
    // 13.3.10절). 천 결과를 되돌리면 bounds를 다시 잰다.
    ComponentBounds CalcBounds(const Transform& world) const noexcept override;
    bool TryBoundsFromAssets(const Transform& world, ComponentAssetBoundsSource& source,
                             ComponentBounds& bounds) const noexcept override;

    // 기반 지역 bounds가 있으면 천 인스턴스 bounds를 지역 공간에서 더한다(UE
    // a.CacheLocalSpaceBounds 기본 1 — 지역 bounds에 AddClothingBounds(Identity)).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;

    // --- morph override(38.9절 — UE SetMorphTarget) ---

    // 이름 target의 override 값을 넣거나 바꾼다. removeZeroWeight이고 |value| ≤
    // MorphOverrideZeroWeight면 뺀다. 적용은 다음 Tick(ApplyMorphTargets)이다. 오류: None 이름·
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
    // 자기 override — 38.9절). disableMorphTarget면 0으로 둔다. 가중치가 달라졌으면 skinning을 다시
    // 쓰게 표시하고 참이다.
    bool RefreshMorphTargets() noexcept;

    // RefreshMorphTargets를 부르고, 가중치가 달라졌으면 skinning을 다시 쓰게 해 렌더러가 새 값을
    // 받게 한다(38.9절). Tick이 부른다. World가 멈춘 동안 값을 보여야 하는 쪽은 프레임마다 직접
    // 부른다. frame은 World의 지금 프레임 번호다. 같은 프레임에 이미 쓴 skinning은 다시 쓰지
    // 않는다.
    //
    // 사용 예(멈춘 미리보기 World):
    //   (void)mesh.SetMorphTarget(smileName, 0.8f);
    //   mesh.ApplyMorphTargets(world.LastStep().frameIndex);
    void ApplyMorphTargets(uint64 frame) noexcept;

    // 기반 Tick(LOD·follower pose·skinning) 뒤 morph를 다시 쓴다(UE RefreshBoneTransforms 순서).
    void OnTick(const TickContext& context) noexcept override;

    // --- 단일 재생(38.10절 — CM7e1, 애니메이션 블렌드는 Docs/Design/AnimationBlend 6.6절) ---
    // 재생하는 애니메이션은 클립이거나 애니메이션 블렌드다. 이름의 Clip은 둘 다를 뜻한다.

    // 단일 노드가 활성인지다(UE single node instance가 있음 — 등록된 AnimationSingleNode에서
    // enableAnimation일 때 시작하고, 해제·모드 바꿈이 끝낸다).
    bool IsSingleNodeActive() const noexcept {
        return singleNodeActive_;
    }

    // 지금 애니메이션이다(UE single node CurrentAsset — 저장하지 않는다). 단일 노드가 시작할 때
    // animationToPlay로 잡고, 끝나면 null이다.
    const SoftObjectRef<AnimationAsset>& CurrentClip() const noexcept {
        return currentClip_;
    }

    // 로드된 클립 사본이다. 로드 전이거나 블렌드를 재생하면 nullptr이다.
    const AnimationClipShared* LoadedClip() const noexcept {
        return loadedClip_.Get();
    }

    // 로드된 블렌드 사본이다. 로드 전이거나 클립을 재생하면 nullptr이다.
    const AnimationBlendShared* LoadedAnimationBlend() const noexcept;

    // Position의 범위다. 클립이면 길이(초), 블렌드면 1이고, 로드 전이면 비어 있다(UE GetLength).
    Optional<float> AnimationLength() const noexcept;

    // 메시·애니메이션 사본이 묶였는지다(같은 스켈레톤·binding 성공, 가산 클립은 아님 — 38.10절
    // CM7e1 4·5).
    bool HasClipBinding() const noexcept {
        return hasClipBinding_;
    }

    // 클립 요청이 통지를 기다리는지다(IsReadyToStart가 본다 — 33.4절).
    bool IsClipLoadPending() const noexcept;

    bool IsReadyToStart() const noexcept override {
        return !IsClipLoadPending() && !IsAnimationGraphLoadPending() &&
               !HasPendingAnimationLayers() && !IsPostProcessLoadPending() &&
               !IsBodyOverrideLoadPending() && SkinnedMeshComponent::IsReadyToStart();
    }

    // --- physics asset body override 물리 재질(PhysicsModule 9.9.12절 PH9e13b) ---

    // 지금 physics asset의 body override 요청이 통지를 기다리는지다(래그돌 생성과 Actor 시작을
    // 미룬다). World 밖·등록 전이면 거짓이다.
    bool IsBodyOverrideLoadPending() const noexcept;

    // 준비 통지가 서로 다른 override 에셋 index의 물리 재질 값을 넣는다(성공이면 material, 로드·
    // 해석 실패면 nullptr — 그 override 없이 다음 순서). 모두 오면 기다리던 래그돌을 만들고, 물리
    // 상태가 이미 있으면 모든 body 재질을 다시 넣는다. 오류: index가 범위 밖이거나 requested가
    // 그 자리 에셋과 다름, 값이 IsValidBodyMaterial이 아님(InvalidArgument — 값 유지).
    Result<void> ApplyBodyOverrideMaterial(usize index, AssetId requested,
                                           const BodyMaterial* material) noexcept;

    // --- 단일 클립 재생 API(38.10절 CM7e2 — UE USkeletalMeshComponent 같은 이름) ---
    // enableAnimation 거짓이거나 단일 노드가 아니면 Warning 뒤 무동작이다(질의는 0·거짓).

    // 지금 애니메이션을 클립이나 애니메이션 블렌드로 바꾸고 멈춘다(위치 0·rate 1·loop 거짓 — UE
    // SetAnimationAsset(asset, false) 뒤 SetPlaying(false)). 블렌드의 입력도 0으로 되돌리므로
    // 입력은 그 뒤에 준다. 저장 필드 animationToPlay는 바꾸지 않는다. 오류: 잘못된 soft 참조,
    // 할당 실패(지금 애니메이션 그대로).
    Result<void> SetAnimation(const SoftObjectRef<AnimationAsset>& clip) noexcept;

    // 단일 노드로 바꾸고 clip을 재생한다(UE PlayAnimation = SetAnimationMode·SetAnimation·Play).
    // 오류: SetAnimation의 오류.
    //
    // 사용 예:
    //   (void)mesh.PlayAnimation(walkClip, true);
    Result<void> PlayAnimation(const SoftObjectRef<AnimationAsset>& clip, bool looping) noexcept;

    void Play(bool looping) noexcept;
    void Stop() noexcept;
    bool IsPlaying() const noexcept;
    // 지금 loop인지다(Rocks 질의 — UE는 instance에서 읽는다).
    bool IsLooping() const noexcept;

    // 위치를 [0, AnimationLength()]로 잘라 둔다(사본이 아직 없으면 붙을 때 자른다). 단위는 클립이면
    // 초, 블렌드면 0에서 1이다. fireEvents는 이전 → 새 위치 구간 이벤트를 보낸다(CM7e3). 오류:
    // 비유한(InvalidArgument).
    Result<void> SetPosition(float seconds, bool fireEvents = true) noexcept;
    float Position() const noexcept;

    // 지금 재생 위치의 pose와 morph 가중치를 바로 평가한다(UE RefreshBoneTransforms). Tick하지 않는
    // World(에셋 썸네일)가 SetPosition 뒤에 부른다. 이어서 RefreshSkinning을 불러야 화면에 나온다.
    // 애니메이션 그래프면 마지막 갱신의 자세다. 단일 노드도 그래프도 재생하지 않거나 follower면
    // 무동작이다.
    //
    // 사용 예:
    //   (void)mesh.SetPosition(clip->playLength * 0.5f, false);
    //   mesh.RefreshBoneTransforms();
    //   (void)mesh.RefreshSkinning(frame);
    void RefreshBoneTransforms() noexcept;

    // 재생 속도다(음수는 거꾸로). 오류: 비유한(InvalidArgument).
    Result<void> SetPlayRate(float rate) noexcept;
    float PlayRate() const noexcept;

    // 애니메이션 블렌드의 입력이다(UE SetBlendSpacePosition). 다음 시간 진행부터 쓰고, 블렌드의
    // 완화 설정에 따라 옮겨 간다. 재생을 시작하고 아직 시간이 흐르지 않았으면 이 입력에서 바로
    // 시작한다. 축이 하나면 y는 쓰지 않는다. 클립을 재생하거나 로드 중이어도 값을 기억한다. 오류:
    // 비유한(InvalidArgument).
    //
    // 사용 예:
    //   (void)mesh.PlayAnimation(moveBlend, true);          // 한 번
    //   (void)mesh.SetAnimationBlendInput(Vec2(speed, 0));  // 프레임마다
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetAnimationBlendInput(Vec2 input) noexcept;
    // 마지막에 준 입력이다(UE GetBlendSpaceState). 단일 노드가 아니면 0이다.
    ROCKS_FUNCTION(Pure, ScriptCallable) Vec2 AnimationBlendInput() const noexcept;
    // 지금 자세가 쓰는 완화한 입력이다. 축 범위 밖일 수 있다. 블렌드를 로드하지 않았으면 0이다.
    ROCKS_FUNCTION(Pure, ScriptCallable) Vec2 SmoothedAnimationBlendInput() const noexcept;
    // 재생 배율 1로 한 바퀴를 도는 시간(초)이다. 입력에 따라 바뀐다. 마커로 맞추면 이끄는 표본의
    // 길이이고, matchMarkerPhases가 켜져 있으면 가중 평균이다. 블렌드를 재생하지 않거나 모든 표본이
    // 한 장이면 0이다(UE GetBlendSpaceLength).
    double AnimationBlendLength() const noexcept;
    // 블렌드가 시작한 뒤 돈 바퀴 수다. 거꾸로 돌면 줄어든다. SetAnimation과 단일 노드의 시작이
    // 0으로 되돌리고, 위치를 옮기는 것은 바꾸지 않는다. 블렌드를 재생하지 않으면 0이다.
    int64 AnimationBlendLoops() const noexcept {
        return blendLoops_;
    }

    // 저장 필드 다섯을 쓰고 initialBlendInput을 0으로 되돌린다. 단일 노드로 바꾼 뒤 진행 0으로
    // pose를 평가한다(UE OverrideAnimationData — 이미 단일 노드면 실행 상태는 그대로). 오류: 비유한
    // 위치·rate, 잘못된 soft 참조, 할당 실패(필드 그대로).
    Result<void> OverrideAnimationData(const SoftObjectRef<AnimationAsset>& clip,
                                       bool looping = true, bool playing = true,
                                       float position = 0.0f, float rate = 1.0f) noexcept;

    // 클립 이벤트다(38.10절 CM7e3 — UE notify·notify state 자리). 단일 노드 pose Tick이 진행 구간의
    // 이벤트를 Triggered → Ended → Began → Ticked 차례로 낸다. suppressNotifyEventDispatch면 내지
    // 않는다. 처리기는 같은 컴포넌트 API를 불러도 된다.
    //
    // 사용 예:
    //   (void)mesh.clipEvent.TryAddLambda([](WeakObjectRef<SkeletalMeshComponent> source,
    //                                        const SkeletalMeshClipEvent& event) noexcept { ... });
    ROCKS_PROPERTY(Category = "Animation", Params = "mesh,event")
    Event<WeakObjectRef<SkeletalMeshComponent>, const SkeletalMeshClipEvent&> clipEvent;

    // 클립 로드 통지가 사본을 넣는다(시험도 부른다). 넣은 뒤 binding을 다시 만든다.
    // 오류: 단일 노드가 아니거나, requested가 지금 클립 참조(경로 없음)와 다르거나 shared가
    // null이면 InvalidArgument(상태 그대로). 옛 사본의 Ended 처리기가 클립을 바꿨으면 Warning 뒤
    // 넣지 않고 성공이다(정상 경합).
    Result<void> ApplyLoadedClip(AssetId requested,
                                 SharedPtr<const AnimationClipShared> shared) noexcept;
    // 애니메이션 블렌드의 사본을 넣는다. 나머지는 ApplyLoadedClip과 같다. 할당 실패도 오류다(재생
    // 자료 없음).
    Result<void> ApplyLoadedAnimationBlend(AssetId requested,
                                           SharedPtr<const AnimationBlendShared> shared) noexcept;

    // --- 애니메이션 그래프(Docs/Design/AnimationGraph 9·15장 — UE Animation Blueprint) ---
    // animationMode가 AnimationGraph인 동안 animationGraph를 재생한다. 그래프는 게임이 준
    // 파라미터로 자세를 만들고, 컴포지션은 그래프의 Slot 노드에 보인다. 그래프를 로드하는 동안이나
    // 재생하지 못할 때는 참조 pose이고 컴포지션은 slotLayers로 덮는다.

    // 재생할 그래프다. 로드하지 않았을 수 있다.
    const SoftObjectRef<AnimationGraph>& GetAnimationGraph() const noexcept {
        return animationGraph_;
    }

    // 그래프를 넣고 animationMode를 AnimationGraph로 바꾼다(UE SetAnimInstanceClass).
    // enableAnimation이 꺼져 있어도 바꾼다. 둘 다 이미 같으면 무동작이다. 다른 그래프를 넣으면
    // SetAnimationParameter로 준 값과 SetAnimationLayer로 고른 레이어를 버린다. 도는 컴포지션은
    // 이어진다. 빈 참조면 그래프를 멈추고 참조 pose를 보인다.
    //
    // 사용 예:
    //   (void)mesh.SetAnimationGraph(heroGraph);               // 한 번
    //   (void)mesh.SetAnimationParameter(speedName, speed);    // 프레임마다
    //
    // 오류: 잘못된 soft 참조 InvalidArgument, 할당 실패. 실패하면 그대로다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetAnimationGraph(const SoftObjectRef<AnimationGraph>& graph) noexcept;

    // 그래프를 재생하고 있는지다. 로드를 기다리거나 재생하지 못했으면 거짓이다.
    ROCKS_FUNCTION(Pure, ScriptCallable)
    bool IsAnimationGraphPlaying() const noexcept;

    // 그래프 요청이 통지를 기다리는지다(IsReadyToStart가 본다).
    bool IsAnimationGraphLoadPending() const noexcept;

    // 로드된 그래프 사본이다. 로드 전이거나 다른 모드면 nullptr이다.
    const AnimationGraphShared* LoadedAnimationGraph() const noexcept;

    // 그래프를 시작할 때 쓸 파라미터 값이다. 레벨에 저장한다.
    Span<const AnimationGraphParameterValue> InitialAnimationParameters() const noexcept {
        return initialParameters_.View();
    }

    // 다음에 그래프를 시작할 때부터 쓴다. 그래프의 선언과 이름이나 타입이 다른 값은 그때 Warning을
    // 내고 쓰지 않는다. 오류: 빈 이름, 유한하지 않은 수, 같은 이름 둘은 InvalidArgument, 할당 실패.
    // 실패하면 그대로다.
    Result<void>
    SetInitialAnimationParameters(Span<const AnimationGraphParameterValue> values) noexcept;

    // 그래프의 무작위 재생이 쓰는 시드다. 0이면 컴포넌트마다 다르다. 같은 시드의 두 캐릭터는 같은
    // 순서로 재생한다. 바꾼 값은 다음에 그래프를 시작할 때부터 쓴다.
    uint32 AnimationRandomSeed() const noexcept {
        return animationRandomSeed_;
    }

    void SetAnimationRandomSeed(uint32 seed) noexcept {
        StoreOnly(&SkeletalMeshComponent::AssignAnimationRandomSeed, seed);
    }

    // 그래프의 파라미터 값을 준다. 다음 갱신부터 쓴다. 값의 타입은 그래프의 선언과 같아야 한다.
    // 정수를 Float 파라미터에 주면 저절로 바꾸지 않고 TypeMismatch다.
    //
    // 그래프를 로드하기 전에도 줄 수 있다. 그때는 적어 두었다가 로드한 뒤 확인하고, 맞지 않으면
    // Warning을 내고 버린다. 준 값은 메시나 모드를 바꾸거나 등록을 해제해도 남고, 다른 그래프를
    // 넣으면 사라진다.
    //
    // 부르는 그래프의 파라미터는 부르는 노드의 이름을 "/"로 이은 경로로 준다("Upper/Recoil").
    // 레이어를 지나는 경로는 지금 레이어에 없어도 기억해 두고, 그런 파라미터가 있는 레이어로 바꾸면
    // 넣는다.
    //
    // "PostProcess/"로 시작하면 후처리 그래프의 것이다(SetPostProcessGraph). 재생 방식과 상관없다.
    //
    // 오류: 빈 이름과 유한하지 않은 수 InvalidArgument, 그래프를 넣지 않았음 NotReady, 로드한
    // 그래프에 없는 이름 NotFound, 다른 타입 TypeMismatch, 부르는 노드의 핀이 정하는 파라미터
    // Unsupported, 할당 실패. 실패하면 앞의 값이 그대로다.
    Result<void> SetAnimationParameter(Name name, bool value) noexcept;
    Result<void> SetAnimationParameter(Name name, int32 value) noexcept;
    Result<void> SetAnimationParameter(Name name, float value) noexcept;
    Result<void> SetAnimationParameter(Name name, Vec2 value) noexcept;
    Result<void> SetAnimationParameter(Name name, Vec3 value) noexcept;
    Result<void> SetAnimationParameter(Name name, Name value) noexcept;
    // 문자열 상수가 bool로 바뀌어 참이 되는 것을 막는다. 이름은 Name으로 준다.
    template <class T>
    Result<void> SetAnimationParameter(Name name, const T* value) noexcept = delete;

    // 다음 갱신에 쓸 파라미터 값이다. SetAnimationParameter로 준 값, 저장된 시작 값, 그래프가
    // 선언한 기본값 가운데 앞의 것이다. 로드하기 전에는 기본값을 모르므로 앞의 둘만 본다. 그런
    // 이름이 없거나 타입이 다르면 비어 있다. 부르는 노드의 핀이 정하는 파라미터는 마지막 갱신의
    // 값이고, 재생하기 전이거나 Name이면 비어 있다.
    Optional<bool> AnimationParameterBool(Name name) const noexcept;
    Optional<int32> AnimationParameterInt(Name name) const noexcept;
    Optional<float> AnimationParameterFloat(Name name) const noexcept;
    Optional<Vec2> AnimationParameterVec2(Name name) const noexcept;
    Optional<Vec3> AnimationParameterVec3(Name name) const noexcept;
    Optional<Name> AnimationParameterName(Name name) const noexcept;

    // 그래프에 있는 Layer 노드가 재생할 그래프를 바꾼다(UE LinkAnimClassLayers). layer는 노드의
    // 이름이고, 다른 그래프 안의 것이면 부르는 노드를 이은 경로다("Upper/Aim"). 로드가 끝날 때까지
    // 옛 레이어를 재생하고, 보이던 레이어는 노드의 blendDuration 동안 이어서 바뀐다. 이미 그
    // 그래프면 다시 시작하지 않는다. 빈 참조는 ResetAnimationLayer와 같다.
    //
    // 그래프를 로드하기 전에도 부를 수 있다. 그때는 고른 레이어까지 로드한 뒤에 재생을 시작한다.
    // 고른 것은 메시나 모드를 바꾸거나 등록을 해제해도 남고, 다른 그래프를 넣으면 사라진다. 레이어
    // 안의 레이어는 지금 없어도 기억해 두고 바깥 레이어가 바뀌어 생기면 넣는다.
    //
    // 사용 예:
    //   (void)mesh.SetAnimationLayer(upper, rifleLayer);
    //   (void)mesh.SetAnimationParameter(recoil, 0.6f);          // "Upper/Recoil"
    //   (void)mesh.ResetAnimationLayer(upper);
    //
    // 로드한 그래프가 노드의 입력이나 파라미터와 맞지 않거나, 스켈레톤이 다르거나, 자기를 다시
    // 부르거나, 로드하지 못하면 Warning을 내고 옛 레이어를 계속 재생한다.
    //
    // "PostProcess/"로 시작하면 후처리 그래프의 레이어다.
    //
    // 오류: 빈 이름, 잘못된 참조, 하위 객체 경로가 있는 참조 InvalidArgument, 그래프를 넣지 않았음
    // NotReady, 로드한 그래프에 그런 레이어가 있을 수 없음 NotFound, 고른 레이어가 너무 많음
    // CapacityExceeded, 할당 실패. 실패하면 그대로다.
    Result<void> SetAnimationLayer(Name layer, const SoftObjectRef<AnimationGraph>& graph) noexcept;
    // 여러 레이어를 함께 바꾼다. 모두 로드된 뒤 같은 갱신에 바뀐다. 로드하지 못하거나 맞지 않는
    // 것은 옛 레이어로 두고 나머지를 바꾼다. 오류: SetAnimationLayer와 같다. 같은 레이어가 둘이면
    // InvalidArgument다. 후처리의 것과 섞어도 그렇다. 실패하면 하나도 바꾸지 않는다. 사용 예:
    // AnimationLayerChoice.h.
    Result<void> SetAnimationLayers(Span<const AnimationLayerChoice> choices) noexcept;
    // 노드의 기본 그래프로 되돌린다(UE UnlinkAnimClassLayers). 오류: SetAnimationLayer와 같다.
    Result<void> ResetAnimationLayer(Name layer) noexcept;

    // 고른 레이어가 로드를 기다리는지다. 함께 바꾸는 것과 바깥 레이어의 로드도 센다. 바깥 레이어를
    // 로드하는 동안에는 그 안의 것도 바뀌지 않는다. 후처리 그래프를 정할 메시를 기다리는 동안에도
    // 참이다.
    bool IsAnimationLayerLoadPending(Name layer) const noexcept;

    // 마지막으로 고른 그래프다. 로드를 기다리는 것도 준다. 기본 그래프면 null이다.
    AssetId AnimationLayer(Name layer) const noexcept;

    // 그래프에 있는 상태 기계의 지금 상태다(UE GetCurrentStateName). 부르는 그래프의 것은 부르는
    // 노드의 이름을 이은 경로로 읽는다("Upper/Aim"). 후처리 그래프의 것은 "PostProcess/"로
    // 시작한다. 이름은 그래프에서 준 상태 기계의 이름이다. 아직 갱신하지 않았거나 분기점에 머물면
    // 빈 이름이다. 그래프를 재생하지 않거나 그런 상태 기계가 없으면 비어 있다.
    //
    // 사용 예:
    //   const Optional<Name> state = mesh.CurrentAnimationState(locomotion);
    //   const bool isLanding = state && *state == landing;
    Optional<Name> CurrentAnimationState(Name machine) const noexcept;
    // 마지막 갱신에서 상태가 상태 기계 안에서 차지한 비율이다(0–1, UE GetInstanceStateWeight).
    // 섞이는 동안에는 여러 상태가 0보다 크다. 그런 상태 기계나 상태가 없으면 비어 있다.
    Optional<float> AnimationStateWeight(Name machine, Name state) const noexcept;
    // 지금 상태에 머문 시간(초)이다(UE GetInstanceCurrentStateElapsedTime). 그런 상태 기계가 없으면
    // 비어 있다.
    Optional<double> AnimationStateSeconds(Name machine) const noexcept;

    // 상태 기계의 지금 상태가 바뀌었다. 그 프레임의 clipEvent보다 먼저 온다. 첫 상태에 들어간 것도
    // 오고, 한 프레임에 여러 상태를 지나면 지난 순서로 모두 온다. suppressNotifyEventDispatch와
    // 상관없다. 처리기는 같은 컴포넌트 API를 불러도 된다.
    //
    // 사용 예: AnimationStateChange.h.
    ROCKS_PROPERTY(Category = "Animation", Params = "mesh,change")
    Event<WeakObjectRef<SkeletalMeshComponent>, const AnimationStateChange&> animationStateChanged;

    // 상태 기계에 전이를 부탁한다(UE RequestTransitionEvent). 조건 그래프의 Transition Requested
    // 노드가 읽고, 전이가 일어나면 사라진다. 점프 버튼처럼 한순간의 일을 놓치지 않고 두 번 쓰지도
    // 않게 한다. 요청은 options.lifetime 동안 월드 시간으로 남는다.
    //
    // 그래프를 로드하기 전에도 부를 수 있다. 그때는 적어 두었다가 재생을 시작할 때 넣고, 유지
    // 시간도 그때부터 잰다. 다른 그래프를 넣거나 모드를 바꾸면 사라진다.
    //
    // 사용 예:
    //   (void)mesh.RequestAnimationTransition(jumpName);       // 버튼을 누른 순간 한 번
    //
    // 후처리 그래프에는 "PostProcess/Jump"처럼 부탁한다. 앞을 붙이지 않으면 주 그래프에만 간다.
    //
    // 오류: 빈 이름, 0 이하이거나 유한하지 않은 lifetime은 InvalidArgument, 그래프를 넣지 않았거나
    // 모드가 AnimationGraph가 아니면 NotReady, 할당 실패. 후처리는 모드와 상관없고, 그래프가 없거나
    // 껐거나 다른 pose를 따르는 중이면 NotReady다. 그런 이름을 읽는 조건이 없는 것은 오류가
    // 아니다.
    Result<void>
    RequestAnimationTransition(Name name,
                               const AnimationTransitionRequestOptions& options = {}) noexcept;

    // 아직 쓰지 않은 그 이름의 요청을 모두 지운다. 빈 이름이면 주 그래프의 것 전부이고,
    // "PostProcess"면 후처리 그래프의 것 전부다(UE ClearTransitionEvents,
    // ClearAllTransitionEvents).
    void ClearAnimationTransitionRequests(Name name = Name()) noexcept;

    // 그래프 로드 통지가 사본을 넣는다(시험과 AssetManager 없는 호스트도 부른다). 앞 사본의 구간
    // 이벤트를 끝내고, 메시가 있으면 바로 시작한다. 재생하지 못하면 Error 로그를 내고 참조 pose로
    // 둔다. 오류: 등록되지 않았거나, 모드가 AnimationGraph가 아니거나, requested가 지금 그래프
    // 참조와 다르거나, shared가 null이면 InvalidArgument, 할당 실패. 그때는 그대로다.
    Result<void> ApplyLoadedAnimationGraph(AssetId requested,
                                           SharedPtr<const AnimationGraphShared> shared) noexcept;

    // 레이어 로드 통지가 사본을 넣는다(시험과 AssetManager 없는 호스트도 부른다). 묶음의 로드가
    // 모두 끝났으면 바꾼다. 오류: 등록되지 않았거나, 모드가 AnimationGraph가 아니거나, layer에 고른
    // 그래프가 requested가 아니거나, shared가 null이면 InvalidArgument. 그때는 그대로다.
    Result<void> ApplyLoadedAnimationLayer(Name layer, AssetId requested,
                                           SharedPtr<const AnimationGraphShared> shared) noexcept;

    // --- 진단 ---

    // 지금 재생하는 것을 사람이 읽을 여러 줄의 영어로 out에 붙인다: 그래프, 파라미터, 레이어, 상태
    // 기계, 재생, 노드, 컴포지션, 후처리. 컴포넌트를 바꾸지 않으므로 이벤트 처리기 안에서도 부를 수
    // 있다. 오류: 할당 실패, 이름 pool의 오류. 그때까지 붙인 글은 남는다. 길이가 정해진 builder면
    // 넘친 글을 버리고 성공한다. 잘렸는지는 out.Truncated()로 안다.
    //
    // 사용 예:
    //   StringBuilder<4096> text(allocator);
    //   if (auto described = mesh.DescribeAnimation(text); !described) { return described; }
    //   Log::Info(LogGame, "{Animation}", text.View());
    //
    // lines를 주면 쓴 줄마다 out 안의 자리와 종류를 끝에 붙인다. 오류가 나면 그때까지의 줄이다.
    Result<void>
    DescribeAnimation(StringBuilderBase& out, const SkeletalMeshAnimationDescription& parts = {},
                      Array<SkeletalMeshAnimationLine>* lines = nullptr) const noexcept;

    // role의 그래프가 마지막 갱신에 한 일을 out에 모은다(AnimationGraphInstance::CollectTrace).
    // 편집기의 실행 표시와 도구가 프레임마다 부른다. out에는 연결의 포인터가 있으므로 컴포넌트를
    // 다시 진행하거나 바꾸기 전까지만 읽는다. 오류: 그 그래프가 돌지 않음 NotReady(후처리가 LOD
    // 때문에 쉬는 동안도 같다), 할당 실패. 그때 out은 비어 있다.
    //
    // 사용 예(배열을 다시 쓰도록 trace를 들고 있는다):
    //   if (mesh.CollectAnimationTrace(SkeletalMeshGraphRole::Main, trace_)) { ... }
    Result<void> CollectAnimationTrace(SkeletalMeshGraphRole role,
                                       AnimationGraphTrace& out) const noexcept;

    // role의 그래프에서 마지막 갱신에 돈 노드 가운데 상태를 View로 보이는 것마다 visitor(view)를
    // 부른다(AnimationGraphInstance::ForEachDebugView). 그 그래프가 돌지 않으면 부르지 않는다.
    // view는 부르는 동안만 유효하고, 그동안 이 컴포넌트를 진행하거나 바꾸지 않는다.
    template <typename View, typename Visitor>
    void ForEachAnimationDebugView(SkeletalMeshGraphRole role, Visitor&& visitor) const noexcept {
        VisitAnimationDebugViews(role, AnimationDebugVisitor::Of<View>(visitor));
    }

    // 마지막 갱신에 그래프의 값이 가졌던 값이다(AnimationGraphInstance::TracedValue). graph는
    // CollectAnimationTrace가 준 graphs의 번호다. role의 그래프가 돌지 않거나, 그 갱신에 계산하지
    // 않은 값이면 비어 있다.
    Optional<AnimationValueSlot> TracedAnimationValue(SkeletalMeshGraphRole role, uint32 graph,
                                                      AnimationValueRef value) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // --- 편집기의 진행과 디버그(Docs/Design/AnimationGraph 21.5.2절, 21.7.4절) ---

    // 편집 World의 미리 보기 캐릭터를 deltaSeconds만큼 진행하고 자세를 만든다. OnTick이 하는 일을
    // 같은 순서로 한다: LOD, 진행, 평가, 이벤트, skinning, morph. 물리 섞기와 천은 하지 않는다.
    //
    // World::UpdateEditorFrame 뒤에 프레임마다 한 번 부른다. deltaSeconds가 0이면 시간은 멈춘 채
    // 지금 파라미터로 자세만 다시 만든다. 편집 World에서 그래프가 보는 시계는 World의 것이 아니라
    // 컴포넌트가 진행한 시간의 합이다. 그래서 멈춘 동안 전이 요청의 유지 시간도 멈춘다.
    //
    // 사용 예:
    //   (void)world.With<SkeletalMeshComponent>(preview, [&](SkeletalMeshComponent& mesh) noexcept
    //   {
    //       advanced = mesh.AdvanceInEditor(isPaused ? 0.0 : frameSeconds * speed);
    //   });
    //
    // 오류: World에 등록하지 않음 NotReady, World의 종류가 Editor나 Preview가 아님 Unsupported,
    // 유한하지 않거나 음수인 시간 InvalidArgument, 애니메이션 이벤트나 pose 확정 알림의 처리기
    // 안에서 부름 Busy.
    Result<void> AdvanceInEditor(double deltaSeconds) noexcept;

    // 다음 갱신에 상태 기계가 섞지 않고 state로 들어간다(UE Set Active State). 도는 전이는 버리고,
    // 조건은 그다음 갱신부터 본다. 상태의 알림과 이벤트는 보통 전이와 같다. machine은
    // CurrentAnimationState의 것과 같은 경로다. 다음 갱신 전에 두 번 부르면 뒤의 것만 남고, 그
    // 사이에 새 그래프나 레이어가 들어오면 버린다. 게임과 Tryout의 캐릭터에도 쓴다.
    //
    // 오류: 그런 상태 기계나 상태가 없거나 state가 분기점임 NotFound, 경로가 가리키는 주 그래프나
    // 후처리가 돌지 않거나(후처리가 없거나 LOD 때문에 쉬는 것도 같다) 마지막 갱신에 그 상태 기계가
    // 돌지 않음 NotReady.
    Result<void> DebugSetAnimationState(Name machine, Name state) noexcept;

    // 다음 갱신에 클립 재생 노드를 position(초)으로 옮기고 거기서부터 진행한다. 건너뛴 구간의
    // 이벤트는 내지 않는다. 동기 그룹에 있으면 나머지가 이 재생을 따른다. 범위를 넘은 위치는 끝으로
    // 자른다. graph는 그래프의 경로이고(주 그래프면 빈 이름, 후처리면 "PostProcess"), program과
    // node는 그 그래프를 컴파일한 해시(AnimationGraphData::programHash)와 pose 노드의 번호다.
    //
    // 오류: 유한하지 않은 위치 InvalidArgument, 그런 그래프나 노드가 없거나 클립 재생이 아님
    // NotFound, 주 그래프나 후처리가 돌지 않거나(DebugSetAnimationState와 같다) 노드가 마지막
    // 갱신에 돌지 않았거나 다른 프로그램이 돎 NotReady, 컴포지션이 이끄는 동기 그룹에 있음
    // Unsupported.
    Result<void> DebugSetPlaybackPosition(Name graph, const ContentHash& program, uint32 node,
                                          double position) noexcept;

    // role의 그래프에서 keys의 노드가 내는 자세를 평가마다 남긴다. 부탁은 평가
    // AnimationPoseCaptureEvaluations번 뒤에 저절로 끝나므로 보는 동안 프레임마다 부른다. 새 열쇠가
    // 있었으면 참이다. 그래프를 다시 시작하거나 새 판이 들어오면 부탁도 사라진다. 자세한 것은
    // AnimationGraphInstance의 같은 함수에 있다. 오류: 그 그래프가 돌지 않음
    // NotReady(CollectAnimationTrace와 같다), 할당 실패.
    Result<bool> DebugCapturePoses(SkeletalMeshGraphRole role,
                                   Span<const AnimationPoseCaptureKey> keys) noexcept;
    // 남긴 자세다. 부탁한 적이 없거나 끝났거나 그 그래프가 돌지 않으면 nullptr이다. 이 컴포넌트를
    // 다시 진행하거나 바꾸기 전까지만 읽는다.
    const AnimationCapturedPose*
    DebugCapturedPose(SkeletalMeshGraphRole role,
                      const AnimationPoseCaptureKey& key) const noexcept;

    // path의 Layer 노드에 고른 그래프가 어떻게 됐는지와 그 자리에서 지금 도는 그래프다.
    // AnimationLayer는 고른 것만 답하지만 이것은 넣지 못한 까닭도 답한다. 로드하지 못하거나 맞지
    // 않아 버린 것의 까닭은 같은 경로를 다시 고르거나 다른 그래프를 넣을 때까지 남는다. path는
    // SetAnimationLayer의 것과 같다. 재생하지 않는 동안에는 고른 것이 있으면 Pending, 없으면
    // Default다.
    //
    // 사용 예(편집기의 레이어 줄):
    //   const AnimationLayerState state = mesh.DebugAnimationLayer(upper);
    //   if (state.placement == AnimationLayerPlacement::Rejected) { ...state.status... }
    AnimationLayerState DebugAnimationLayer(Name path) const noexcept;

    // role의 그래프를 처음부터 다시 시작한다(편집기의 Restart). 새 판을 로드했을 때와 같은 길을
    // 간다. 준 파라미터 값과 고른 레이어, 도는 컴포지션은 남는다. 기다리던 전이 요청은 버리고,
    // 주 그래프면 관성 블렌드도 버려 앞 자세에서 섞지 않는다. 진행 중이던 구간 이벤트는 끝을 낸다.
    //
    // 오류: 그 그래프가 돌지 않음 NotReady(LOD 때문에 쉬는 후처리와 애니메이션을 끈 컴포넌트도
    // 같다), 진행하는 중이거나 애니메이션 이벤트의 처리기 안, AdvanceInEditor가 낸 pose 확정 알림의
    // 처리기 안 Busy, 다시 시작하지 못함(할당 실패). 마지막 경우에는 새 판을 시작하지 못했을 때처럼
    // 재생이 멈춘다.
    Result<void> DebugRestartAnimation(SkeletalMeshGraphRole role) noexcept;

    // 다른 캐릭터에서 읽은 자세를 그대로 보인다. 부르는 동안 자기 재생, 컴포지션, 후처리는 시간이
    // 멈추고 이벤트를 내지 않는다. 다음에 부르거나 그만둘 때까지 같은 자세다. 두 World 사이라
    // leader pose를 쓸 수 없는 편집기의 미리 보기가 Tryout의 캐릭터를 따라 할 때 쓴다.
    //
    // mesh는 자세가 나온 메시다. 이 컴포넌트에도 같은 메시를 먼저 넣는다. lod는 morphs의 차례를
    // 정하는 LOD(그 캐릭터의 RenderLod)이고, 그릴 LOD는 SetForcedLodModel로 따로 맞춘다. pose는
    // component 공간의 모든 본이다. 받은 값은 복사한다. 화면에는 다음 진행(AdvanceInEditor)이
    // 보낸다.
    //
    // 사용 예(프레임마다. pose와 morphs는 다른 World에서 복사해 둔 것이다):
    //   (void)mesh.SetForcedLodModel(lod + 1);
    //   (void)mesh.DebugShowPose(heroMesh, lod, pose.View(), morphs.View());
    //   (void)mesh.AdvanceInEditor(0.0);
    //
    // 오류: 다른 컴포넌트의 pose를 따르는 중 Unsupported, 애니메이션 이벤트의 처리기 안 Busy,
    // 메시가 다르거나 아직 로드하지 않았거나 본이나 morph의 수가 다름(다른 판) NotReady, 할당 실패.
    // 실패하면 앞의 자세가 그대로다.
    Result<void> DebugShowPose(AssetId mesh, int32 lod, Span<const Transform3f> pose,
                               Span<const float> morphs) noexcept;
    // 받은 자세를 버리고 자기 재생으로 돌아간다. 시간은 멈춘 데서 이어진다. 보이는 것이 없으면
    // 할 일이 없다.
    void DebugStopShowingPose() noexcept;

    // 준 파라미터 값을 values로 통째로 바꾼다. SetAnimationParameter로 준 것도 사라지고, 빠진
    // 파라미터는 시작 값이나 그래프의 기본값으로 돌아간다. 다음 갱신부터 쓴다. 이름은 경로이고
    // "PostProcess/"로 시작하면 후처리의 것이다. 둘을 함께 바꾼다.
    //
    // 지금 그래프에 없거나 타입이 다른 값은 알리지 않고 기억한다. 새 판이 시작할 때 맞으면 첫
    // 갱신 전에 넣는다. 다른 그래프를 넣으면 버린다. 뒤에 SetAnimationParameter로 준 값이 이것을
    // 덮는다.
    //
    // 사용 예(편집기가 값을 고칠 때마다):
    //   (void)mesh.DebugReplaceAnimationParameters(values.View());
    //
    // 오류: 빈 이름이나 유한하지 않은 수, 이름과 타입이 함께 같은 값이 둘 InvalidArgument, World에
    // 없고 메시도 없어 경로를 읽을 수 없음 NotReady, 할당 실패. 실패하면 앞의 것이 그대로다.
    Result<void>
    DebugReplaceAnimationParameters(Span<const AnimationGraphParameterValue> values) noexcept;

    // 재생이 끝난 커브(컴포지션과 후처리까지)를 values로 덮는다. 정한 값 전부를 바꾸고, 빈 목록이면
    // 덮지 않는다. 재생하는 것이 없거나 allowAnimCurveEvaluation을 꺼도 덮는다. 다음
    // AdvanceInEditor부터 morph와 PoseView가 덮은 값을 쓴다. 메시나 그래프를 바꿔도 남는다. 재생과
    // 관성 블렌드는 덮은 값을 모르므로 풀면 곧 원래 값이다. EvaluateAnimationBones 같은 질의도
    // 덮지 않는다.
    //
    // 사용 예(편집기의 Curves 탭):
    //   const CurveValue smile[] = {{smileName, 1.0f}};
    //   (void)mesh.DebugOverrideCurves(smile);
    //
    // 오류: 빈 이름이나 겹치는 이름, 유한하지 않은 값 InvalidArgument, World의 종류가 Editor나
    // Preview가 아님 Unsupported, 할당 실패. 실패하면 앞의 것이 그대로다.
    Result<void> DebugOverrideCurves(Span<const CurveValue> values) noexcept;
    // 덮기 전의 커브다. 차례는 CurveSet::Values와 같다. 덮은 것까지 든 커브는 PoseView().curves다.
    // 다음에 자세를 평가할 때까지 유효하다.
    Span<const CurveValue> DebugAnimatedCurves() const noexcept;
#endif

    // --- 후처리 그래프(Docs/Design/AnimationGraph 19.9절 — UE Post Process Animation Blueprint)
    // --- 재생이 끝난 pose를 받아 고치는 그래프다. 재생 방식과 상관없이, 컴포지션과 관성 블렌드
    // 뒤에 돈다. 메시에 있으면 그 메시를 쓰는 모든 컴포넌트에서 돌고, 컴포넌트에 넣으면 메시의 것
    // 대신 그것을 쓴다. 다른 컴포넌트의 pose를 따르는 동안과 forceRefPose인 동안에는 돌지 않는다.
    //
    // 그래프에는 입력 pose 노드가 하나 있어야 하고 스켈레톤이 메시와 같아야 한다. 아니면 Error를
    // 내고 돌리지 않는다. 주 그래프와 같은 그래프면 돌리지 않는다. 그래프의 root motion은 쓰지
    // 않고, 컴포지션은 보이지 않는다. 이벤트는 주 재생의 것 다음에 clipEvent로 온다.
    //
    // 파라미터, 레이어, 상태 기계, 전이 요청은 주 그래프와 같은 함수에 "PostProcess/"로 시작하는
    // 경로를 준다.
    //
    // 사용 예:
    //   (void)mesh.SetPostProcessGraph(lookAtGraph);
    //   (void)mesh.SetAnimationParameter(lookAtAlpha, 1.0f);   // "PostProcess/LookAtAlpha"
    //   mesh.SetPostProcessEnabled(false);                     // 멈춘다

    // 메시의 것 대신 쓰는 그래프다. 비어 있으면 메시의 것을 쓴다.
    const SoftObjectRef<AnimationGraph>& GetPostProcessGraph() const noexcept {
        return postProcessGraph_;
    }

    // 쓰는 그래프가 바뀌면 그 그래프에 준 파라미터 값과 레이어를 버린다. 새 그래프의 pose는 로드한
    // 뒤에 보인다. 오류: 잘못된 soft 참조 InvalidArgument, 할당 실패. 실패하면 그대로다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetPostProcessGraph(const SoftObjectRef<AnimationGraph>& graph) noexcept;

    bool IsPostProcessEnabled() const noexcept {
        return postProcessEnabled_;
    }

    // 끄면 다음에 pose를 계산할 때부터 고치기 전의 pose가 보인다. 켜면 처음부터 시작한다. 준 값과
    // 레이어는 남는다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetPostProcessEnabled(bool isEnabled) noexcept;

    int32 PostProcessMaxLod() const noexcept {
        return postProcessMaxLod_;
    }

    // 예측 LOD가 이보다 크면 멈추고, 돌아오면 이어 간다. −1이면 늘 돈다. 메시에도 같은 값이 있고
    // 둘 다 지켜야 돈다. 오류: −1보다 작음 InvalidArgument.
    Result<void> SetPostProcessMaxLod(int32 lod) noexcept;

    // 후처리 그래프를 시작했는지다. LOD 때문에 멈춘 동안에도 참이다.
    bool IsPostProcessPlaying() const noexcept;

    // 후처리 그래프나 그 레이어가 로드를 기다리는지다(IsReadyToStart가 본다).
    bool IsPostProcessLoadPending() const noexcept;

    // 로드한 후처리 그래프다. 로드 전이거나 쓰는 것이 없으면 nullptr이다.
    const AnimationGraphShared* LoadedPostProcessGraph() const noexcept;

    // 후처리 그래프의 로드 통지가 사본을 넣는다(시험과 AssetManager 없는 호스트도 부른다). 메시가
    // 있으면 바로 시작한다. 오류: 지금 쓸 후처리 그래프가 requested가 아니거나 shared가 null이면
    // InvalidArgument. 그때는 그대로다.
    Result<void> ApplyLoadedPostProcessGraph(AssetId requested,
                                             SharedPtr<const AnimationGraphShared> shared) noexcept;

    // --- 애니메이션 컴포지션(Docs/Design/AnimationComposition 6.1·6.9절 — UE Montage_*) ---
    // 단일 클립과 상관없이 재생한다. 시간은 단일 클립과 같은 조건에서 흐른다(pauseAnims·
    // noSkeletonUpdate·enableAnimation, globalAnimRateScale). 처리기 안에서도 부를 수 있다.
    //
    // 조작 함수의 오류: 끝났거나 다른 컴포넌트의 핸들이면 StaleHandle, 끊긴 재생에 할 수 없는
    // 일이면 Unsupported, 로드를 기다리는 재생의 섹션·위치면 NotReady, 값이 잘못되면
    // InvalidArgument, 없는 섹션이면 NotFound, 할당 실패는 그 오류다. 실패하면 상태는 그대로다.

    // composition을 재생한다. 이미 로드됐으면 이 호출 안에서 시작하고, 아니면 로드한 뒤 시작한다.
    // 어느 쪽이든 핸들을 돌려주고, 핸들마다 마지막 통지로 Ended나 NotStarted를 정확히 한 번 낸다.
    //
    // 사용 예:
    //   auto attack = mesh.PlayAnimationComposition(attackAsset);
    //   if (!attack) { return attack.Error(); }
    //   (void)mesh.SetNextAnimationCompositionSection(attack.Value(), swing1, swing2);
    //
    // 오류: 등록되지 않았거나 enableAnimation이 꺼졌거나 다른 pose를 따르는 중이거나 World에 에셋
    // loader가 없으면 Unsupported, 메시나 Custom 커브가 없으면 NotReady, 스켈레톤이 다르거나
    // customCurve가 FloatCurveAsset이 아니거나 같은 id를 PlayClipInSlot의 클립으로 쓰고 있으면
    // TypeMismatch, 로드를 기다리는 컴포지션이 너무 많으면
    // CapacityExceeded, 잘못된 참조·설정이면 InvalidArgument, 없는 섹션이면 NotFound, 로드
    // 요청·읽기·할당의 오류.
    Result<AnimationCompositionHandle>
    PlayAnimationComposition(const SoftObjectRef<AnimationComposition>& composition,
                             const AnimationCompositionPlayOptions& options = {}) noexcept;

    // 재생하지 않고 로드만 해 둔다. 등록을 해제할 때까지 쥔다(재생에 쓴 것과 함께 32개까지 —
    // 넘으면 오래전에 쓴 것부터 놓는다). 오류: PlayAnimationComposition의 참조·로드 오류, 등록되지
    // 않았으면 Unsupported.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void>
    PreloadAnimationComposition(const SoftObjectRef<AnimationComposition>& composition) noexcept;

    // 재생 자료를 넣고 그것을 기다리던 재생을 시작한다(시험과 AssetManager 없는 호스트가 부른다).
    // 오류: null이면 InvalidArgument, 등록되지 않았으면 Unsupported, 같은 id를 클립으로 쓰고 있으면
    // TypeMismatch, 자리가 없으면 CapacityExceeded, 할당 실패.
    Result<void>
    ApplyLoadedAnimationComposition(AssetId composition,
                                    SharedPtr<const AnimationCompositionShared> shared) noexcept;

    // 에셋을 만들지 않고 클립 하나를 slot에 재생한다(6.10절 — UE Play Slot Animation as Dynamic
    // Montage). Default 섹션 하나짜리 컴포지션과 같으므로 돌려준 핸들로 위의 함수를 모두 쓴다.
    // 통지와 상태의 에셋은 clip이다. 같은 그룹의 앞 재생을 끊는다.
    //
    // 사용 예:
    //   ClipInSlotOptions options;
    //   options.loopCount = 3.0f;
    //   auto wave = mesh.PlayClipInSlot(waveClip, upperBodySlot, options);
    //
    // 오류: PlayAnimationComposition과 같다. 스켈레톤에 없는 슬롯이면 NotFound, slot이 비었거나
    // 설정이 잘못됐으면 InvalidArgument, 같은 id를 컴포지션으로 쓰고 있으면 TypeMismatch다. 로드한
    // 뒤에야 알게 되면 NotStarted(InvalidOptions)다.
    Result<AnimationCompositionHandle>
    PlayClipInSlot(const SoftObjectRef<AnimationClip>& clip, Name slot,
                   const ClipInSlotOptions& options = {}) noexcept;
    // PreloadAnimationComposition처럼 PlayClipInSlot에 쓸 클립을 미리 로드한다. 32개 한도를
    // 컴포지션과 함께 센다. 같은 id를 컴포지션으로 쓰고 있으면 TypeMismatch다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> PreloadSlotClip(const SoftObjectRef<AnimationClip>& clip) noexcept;
    // ApplyLoadedAnimationComposition처럼 클립의 자료를 넣는다. 오류도 같고, 자료에 재생할 클립이
    // 없으면 InvalidArgument, 같은 id를 컴포지션으로 쓰고 있으면 TypeMismatch다.
    Result<void> ApplyLoadedSlotClip(AssetId clip,
                                     SharedPtr<const AnimationSlotClipShared> shared) noexcept;

    // 재생을 블렌드 아웃해 끝낸다. blendOut이 없으면 에셋의 블렌드 아웃이다. 로드를 기다리던
    // 재생이면 시작하지 않는다. 오류는 위 공통 오류와, Custom 커브가 로드돼 있지 않으면 NotReady,
    // 스켈레톤에 없는 본별 블렌드 프로필이면 InvalidArgument다.
    Result<void> StopAnimationComposition(
        AnimationCompositionHandle handle,
        const Optional<AnimationCompositionBlendOverride>& blendOut = {}) noexcept;
    Result<void> StopAnimationCompositionsInGroup(
        Name slotGroup, const Optional<AnimationCompositionBlendOverride>& blendOut = {}) noexcept;
    Result<void> StopAllAnimationCompositions(
        const Optional<AnimationCompositionBlendOverride>& blendOut = {}) noexcept;

    // 섹션의 시작(역재생이면 끝)으로 간다.
    Result<void> JumpToAnimationCompositionSection(AnimationCompositionHandle handle,
                                                   Name section) noexcept;
    // section 다음에 갈 섹션을 이 재생에서만 바꾼다. next가 비어 있으면 연결을 끊는다.
    Result<void> SetNextAnimationCompositionSection(AnimationCompositionHandle handle, Name section,
                                                    Name next) noexcept;
    // 타임라인 위치(초)로 간다. fireEvents면 두 위치 사이의 일반 이벤트를 다음 Tick에 낸다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetAnimationCompositionPosition(AnimationCompositionHandle handle, float seconds,
                                                 bool fireEvents) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetAnimationCompositionPlayRate(AnimationCompositionHandle handle,
                                                 float rate) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetAnimationCompositionPaused(AnimationCompositionHandle handle,
                                               bool paused) noexcept;

    // 재생 handle이 leaderMesh의 재생 leader와 같은 자리를 지나가게 한다(6.12절 — UE
    // MontageSync_Follow). 두 캐릭터가 함께 하는 동작을 한 박자로 움직일 때 쓴다. 부르면 바로
    // leader의 자리로 간다. leaderMesh는 같은 World의 메시이고 자기 자신이어도 된다. 섹션의 이름과
    // 시간이 같은 컴포지션끼리 쓴다.
    //
    // 사용 예(처치 동작):
    //   auto attack = attacker.PlayAnimationComposition(attackerComposition);
    //   auto hit = victim.PlayAnimationComposition(victimComposition);
    //   if (attack && hit) {
    //       (void)victim.FollowAnimationComposition(hit.Value(), attacker.Handle(),
    //                                               attack.Value());
    //   }
    //
    // 따르는 동안 handle의 섹션, 위치, 연결, 배율, 일시정지를 바꾸는 함수는 Unsupported다. 정지는
    // 된다. 블렌드는 각자의 설정대로 흐른다. 어느 한쪽이 끝나거나 컴포넌트가 사라지면 저절로
    // 풀리고, handle은 그 자리에서 스스로 재생한다. 이미 따르고 있으면 새 leader로 바뀐다. 로드를
    // 기다리는 재생도 쓸 수 있다.
    //
    // 오류(실패하면 앞의 관계가 그대로다): 어느 쪽이든 끝난 재생이거나 leaderMesh가 이 World의
    // SkeletalMeshComponent가 아니면 StaleHandle, 어느 쪽이든 끊겼거나 블렌드 아웃 중이면
    // Unsupported, 자기 자신이면 InvalidArgument, 따르는 관계가 고리가 되면 CycleDetected, 할당
    // 실패.
    Result<void> FollowAnimationComposition(AnimationCompositionHandle handle,
                                            ObjectHandle leaderMesh,
                                            AnimationCompositionHandle leader) noexcept;
    // 따르기를 그만두고 지금 자리에서 마지막 배율로 스스로 재생한다. 따르지 않는 재생이면 아무 일도
    // 하지 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> StopFollowingAnimationComposition(AnimationCompositionHandle handle) noexcept;

    // 재생의 지금 상태다. 끝난 재생이면 비어 있다.
    Optional<AnimationCompositionStatus>
    FindAnimationComposition(AnimationCompositionHandle handle) const noexcept;
    // 재생 중에 바꾼 섹션 연결을 섹션 순서로 out에 담는다.
    Result<void>
    CopyAnimationCompositionLinkOverrides(AnimationCompositionHandle handle,
                                          Array<AnimationCompositionLink>& out) const noexcept;
    // PlayAnimationComposition이나 PreloadAnimationComposition이 로드한 자료다. 에셋의 새 판이 오면
    // 다른 객체가 된다. 도는 재생은 시작할 때의 자료를 끝까지 쓰므로, 편집기는 이것을
    // FindAnimationCompositionSource의 data와 견주어 다시 시작할지 정한다.
    //
    // 새 판을 로드하지 못하면 앞의 자료가 그대로 나온다. 까닭은 로그에 남는다.
    //
    // 오류: 처음 로드하는 중이면 NotReady, 요청하지 않았거나 처음부터 로드하지 못했거나 놓았으면
    // NotFound, 같은 id를 PlayClipInSlot의 클립으로 쓰고 있으면 TypeMismatch.
    Result<SharedPtr<const AnimationCompositionShared>>
    LoadedAnimationComposition(AssetId composition) const noexcept;
    // 재생 하나의 자료와, 그것을 메시와 이은 것이다. 특정 자리까지의 root motion을 미리 뽑을 때
    // 쓴다(ExtractAnimationCompositionRootMotion). 로드를 기다리거나 끝난 재생이면 비어 있다.
    Optional<AnimationCompositionPlaySource>
    FindAnimationCompositionSource(AnimationCompositionHandle handle) const noexcept;
    // slotGroup에서 활성인 재생 가운데 가장 나중에 시작한 것이다. slotGroup이 None이면 모든 슬롯
    // 그룹에서 찾는다. 없으면 null이다.
    AnimationCompositionHandle ActiveAnimationComposition(Name slotGroup) const noexcept;
    // 컴포지션이 pose를 바꾸는 중인지다. 재생이 끝난 뒤의 관성 블렌드도 센다.
    bool IsShowingAnimationCompositions() const noexcept;

    // 컴포지션의 슬롯을 pose에 덮는 순서와 본이다(Docs/Design/AnimationComposition 7.2절). 비어
    // 있으면 온몸을 덮는 DefaultSlot 하나로 본다. 애니메이션 그래프를 재생하는 동안에는 그래프의
    // Slot 노드가 대신한다.
    Span<const AnimationSlotLayer> SlotLayers() const noexcept {
        return slotLayers_.View();
    }

    // 레이어를 모두 바꾼다(깊은 복사). 다음 pose 평가부터 쓴다. 레이어가 없는 슬롯의 재생은
    // 이벤트와 통지만 내고 pose를 바꾸지 않는다.
    //
    // 사용 예(온몸 위에 상체):
    //   Array<AnimationSlotLayer> layers(allocator);
    //   ... // DefaultSlot 레이어와, branches에 척추 본을 넣은 UpperBody 레이어
    //   if (auto set = component.SetSlotLayers(layers.View()); !set) { return set; }
    //
    // 오류: 슬롯이나 본 이름이 비어 있으면 InvalidArgument, 할당 실패. 실패하면 그대로다.
    Result<void> SetSlotLayers(Span<const AnimationSlotLayer> layers) noexcept;

    // --- root motion(Docs/Design/AnimationComposition 8.3절) ---

    // 애니메이션이 움직인 root를 어떻게 쓸지다. 기본은 컴포지션의 움직임만 쓴다.
    rocks::RootMotionMode RootMotionMode() const noexcept {
        return rootMotionMode_;
    }

    // 다음 시간 진행과 pose 평가부터 쓴다.
    void SetRootMotionMode(rocks::RootMotionMode mode) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignRootMotionMode, mode);
    }

    // 자세에 든 root의 움직임(뿌리 본의 변환 속성 RootMotionDelta)으로 Actor를 옮길지다. 기본은
    // Off다. 자세를 계산하는 쪽이 움직임을 정하는 게임에 쓴다(UE AttributeBasedRootMotionComponent
    // — Docs/Design/MotionWarping 4.6절).
    //
    // 사용 예(Control Rig가 Set Animation Attribute로 몸의 움직임을 적는 캐릭터):
    //   mesh.SetAttributeRootMotion(AttributeRootMotion::Velocity);
    //
    // 속성의 값은 앞 평가 뒤로 root가 움직인 양이고 component 공간이다. 평가할 때마다 새로 적어야
    // 한다. 클립에 구운 값은 그 시각의 키라서 프레임 속도에 따라 움직인 양이 달라진다. 움직임은 한
    // 프레임 늦게 나오고, rootMotionMode가 None이나 Discard면 나오지 않는다. root motion이 있는
    // 컴포지션을 재생하는 동안은 컴포지션이 움직인다. 0.5초 넘게 자세를 계산하지 않으면 멈추므로
    // 화면 밖에서도 움직여야 하면 visibilityBasedPoseTick을 AlwaysTickPoseAndRefreshBones로 둔다.
    rocks::AttributeRootMotion AttributeRootMotion() const noexcept {
        return attributeRootMotion_;
    }

    // 다음 시간 진행과 pose 평가부터 쓴다. 끄면 모아 둔 움직임을 버린다.
    void SetAttributeRootMotion(rocks::AttributeRootMotion mode) noexcept {
        ChangeField(&SkeletalMeshComponent::AssignAttributeRootMotion, mode);
    }

    // 지금 Actor를 움직이는 root motion을 재생하는지다(UE IsPlayingRootMotion).
    // AnimationCompositionsOnly면 root motion이 있는 활성 재생이 있거나 자세의 속성이 움직임을 낼
    // 때(attributeRootMotion), Everything이면 늘 참이다.
    // 다른 pose를 따르거나 애니메이션 시간을 진행하지 않는 컴포넌트(enableAnimation이 꺼짐,
    // pauseAnims, noSkeletonUpdate)는 거짓이다.
    bool IsPlayingRootMotion() const noexcept override;

    // 애니메이션 시간을 진행하고 움직임을 준다. Actor를 직접 옮기는 쪽만 부른다(Character의 이동이
    // 부른다). 그 밖의 Actor는 컴포넌트의 Tick이 옮긴다. deltaSeconds에는 globalAnimRateScale이
    // 곱해진다. 컴포넌트가 앞서 스스로 진행한 움직임이 남아 있으면 그 앞에 이어 붙인다. 이
    // 프레임에 컴포넌트가 먼저 Tick했으면 시간을 다시 진행하지 않고 그 Tick의 움직임을 준다.
    Optional<Transform3f> AdvanceRootMotion(double deltaSeconds) noexcept override;

    // 마지막으로 내놓은 움직임이 나온 컴포지션 재생이다(8.6절). 내놓은 움직임은 AdvanceRootMotion이
    // 돌려준 값이거나, 컴포넌트가 스스로 Actor를 옮기는 데 쓴 값이다. 움직임을 고쳐 쓰는 쪽(Motion
    // Warping)이 지나온 범위를 읽는다.
    //
    // 진행한 차례이고, 한 진행 안에서는 재생을 시작한 차례다. AdvanceRootMotion이 앞서 갖고 있던
    // 움직임을 함께 주면 같은 재생이 두 번 나올 수 있다. AnimationCompositionsOnly에서는 motion을
    // 순서대로 이어 붙인 값이 내놓은 움직임이다. 단일 클립과 그래프의 움직임, 자세의
    // 속성(attributeRootMotion)이 낸 움직임은 항목이 없다. 앞서 갖고 있던 움직임과 이번 움직임
    // 가운데 하나만 속성의 것이면 항목은 나머지 하나의 것만 있다.
    //
    // 사용 예:
    //   if (const auto motion = mesh.AdvanceRootMotion(delta); motion) {
    //       for (const auto& source : mesh.RootMotionSources()) { ... }
    //   }
    //
    // 수명: 다음에 시간을 진행하거나, leader를 따르거나, 등록을 해제할 때까지다. 재생을 정지하거나
    // 새로 시작해도 그대로다. 시간을 진행하는 동안에는 비어 있다.
    Span<const AnimationCompositionRootMotionSource> RootMotionSources() const noexcept;

    // RootMotionSources를 내놓을 때마다 바뀌는 번호다. 앞서 본 목록인지 가릴 때 쓴다. 다른
    // 메시의 번호와 견주는 데에는 뜻이 없다.
    uint64 RootMotionSourcesSerial() const noexcept {
        return rootMotionSourcesSerial_;
    }

    // 스스로 진행한 움직임을 갖고 있고 이동 쪽이 아직 가져가지 않았는지다. 참이면
    // RootMotionSources에는 그 움직임의 재생이 아직 보이지 않는다.
    bool HasPendingRootMotion() const noexcept {
        return static_cast<bool>(keptRootMotion_);
    }

    // 지금 시간의 애니메이션 pose에서 bones(BoneIndex의 번호)의 component 공간 변환을 out에
    // 계산한다(8.4절). 단일 클립 위에 컴포지션을 덮은 값이고 물리로 섞은 결과는 넣지 않는다. 그
    // 본과 조상만 계산하므로, pose를 계산하지 않는 전용 서버에서 무기 판정 등에 쓴다. 그래프에
    // IK나 리타깃 노드가 있으면 LOD에서 빠진 본까지 모두 계산한다. 리타깃 노드는 원본 메시가
    // 마지막으로 계산한 pose를 옮긴다. 원본이 보이지 않아 pose를 계산하지 않으면 답이 틀리므로,
    // 그런 원본은 visibilityBasedPoseTick을 AlwaysTickPoseAndRefreshBones로 둔다. 컴포넌트의
    // pose, 시간, 이벤트는 그대로다. 숨긴 본도 계산한다. 같은 bones로 다시 부르면 할당하지 않는다.
    //
    // 사용 예:
    //   const uint16 hand[] = {static_cast<uint16>(mesh.BoneIndex(handName))};
    //   Transform3f transform[1];
    //   if (auto done = mesh.EvaluateAnimationBones(hand, transform); !done) { return done; }
    //
    // 오류: 두 길이가 다르거나 본 번호가 범위 밖이면 InvalidArgument, enableAnimation이 꺼졌거나
    // 다른 pose를 따르는 중이면 Unsupported(따르는 pose는 leader에 묻는다), 메시를 로드하지
    // 않았으면 NotReady, 할당 실패. 실패하면 out은 그대로다.
    Result<void> EvaluateAnimationBones(Span<const uint16> bones, Span<Transform3f> out) noexcept;

    // --- 다른 컴포넌트가 주는 pose(Docs/Design/ControlRig 12.4절 — UE UControlRigAnimInstance) ---
    //
    // 메시가 재생하던 것 대신 다른 컴포넌트가 계산한 pose를 쓴다. 자리는 하나고, 저장하지 않으며,
    // World에서 빠지면 비운다. 후처리 그래프, 물리 섞기, 화면 밖과 예산으로 건너뛰는 프레임,
    // morph는 재생할 때와 같다. 주는 동안 재생 방식과 그래프를 바꾸는 함수는 값만 적고 놓은 뒤에
    // 쓴다. 클립과 컴포지션을 재생하라는 요청은 Unsupported다. root motion은 없다. 다른 메시를
    // 따르는 동안에는 그 메시의 pose가 보이고, enableAnimation이 꺼졌으면 pose가 멈춰 있다.
    //
    // 사용 예:
    //   if (mesh.PoseSource() != Handle()) {
    //       if (auto taken = mesh.TakePose(Handle()); !taken) { return taken; }
    //   }
    //   return mesh.GivePose(Handle(), local, channels); // 메시의 다음 pose 갱신이 쓴다
    //   ...
    //   mesh.ReleasePose(Handle());                    // 설정한 재생을 처음부터 한다

    // 이 메시의 pose를 source 컴포넌트가 준다. 재생하던 그래프, 클립, 컴포지션을 끝내고 구간
    // 이벤트의 끝을 낸다. 보이던 pose는 다음 pose 갱신까지 남고, 그때까지 GivePose를 부르지 않으면
    // 참조 pose가 된다. 이미 source가 주고 있으면 아무것도 하지 않는다. 오류: source가 null이거나
    // 이 컴포넌트면 InvalidArgument, 등록되지 않았거나 메시를 로드하지 않았으면 NotReady, 등록된
    // 다른 컴포넌트가 주고 있으면 AlreadyExists, 다른 메시의 pose를 따르면 Unsupported, 끝을 받은
    // 처리기가 자리를 놓으면 StaleHandle, 할당 실패.
    Result<void> TakePose(ObjectHandle source) noexcept;
    // TakePose를 부르면 될지다. 아무것도 바꾸지 않는다. 오류는 TakePose와 같다(StaleHandle과 할당
    // 실패는 빼고).
    Result<void> CanTakePose(ObjectHandle source) const noexcept;

    // 본마다의 local과 커브와 애니메이션 속성을 준다. 복사하므로 부른 뒤에 지워도 된다. 속성을 섞는
    // 방식은 프로젝트 설정의 것을 쓴다. 메시를 바꾸면 버리므로 새 메시에 맞춰 다시 준다. 오류:
    // source가 주는 쪽이 아니면 StaleHandle, 메시를 로드하지 않았으면 NotReady, local의 길이가
    // 메시의 본 수와 다르거나 속성의 본 번호가 그 수를 넘으면 InvalidArgument, 할당 실패. 실패하면
    // 앞서 준 pose가 남는다.
    Result<void> GivePose(ObjectHandle source, Span<const Transform3f> local,
                          const PoseChannels& channels) noexcept;

    // 자리를 비우고 설정한 재생을 처음부터 시작한다. source가 주는 쪽이 아니면 아무것도 하지
    // 않는다.
    void ReleasePose(ObjectHandle source) noexcept;

    // pose를 주는 컴포넌트다. 없으면 null이다.
    ObjectHandle PoseSource() const noexcept;
    // source가 GivePose로 준 pose를 지금 갖고 있는지다. 메시가 바뀌면 준 pose를 버리므로, 같은 것을
    // 다시 주지 않으려는 쪽은 PoseSource가 아니라 이것으로 견준다.
    bool HoldsPoseOf(ObjectHandle source) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // --- 편집 미리 보기의 본 옮기기(38.16절 — UE UAnimPreviewInstance) ---
    //
    // 재생 중인 자세에서 고른 본만 더 옮긴다. 자식 본은 함께 움직이고 나머지는 애니메이션을 그대로
    // 따른다. skinning, 소켓, 물리 body, 천이 모두 옮긴 자세를 쓴다. 저장하지 않으며, 본 이름으로
    // 기억하므로 메시나 클립을 바꿔도 남는다(UE는 클립을 바꾸면 비운다). 메시에 없는 본의 값은
    // 기억만 한다. forceRefPose를 켜거나 leader의 자세를 따르는 동안에는 보이지 않는다.
    // enableAnimation이 꺼졌거나 noSkeletonUpdate를 켠 동안에는 자세가 멈춰 있어, 다시 켠 뒤에
    // 바뀐 목록을 따른다. EvaluateAnimationBones의 결과에는 들지 않는다.

    // 본의 값을 넣거나 바꾸고 자세를 바로 다시 계산한다(UE ModifyBone). 애니메이션 이벤트의 처리기
    // 안에서 바꾸면 그 진행이 끝난 뒤의 계산이 따른다. offset은 재생 중인 본의
    // 좌표계에서 더하는 변환이다: 새 local = offset × 재생 중인 local. bone은 World의 이름 풀에
    // 있는 이름이다.
    //
    // 사용 예(머리를 z축으로 30도 돌린다):
    //   const Quatd turn =
    //       Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(30.0));
    //   const Transform offset(turn, Vec3d::Zero(), Vec3d::One());
    //   if (auto set = mesh.SetPreviewBoneOffset(headName, offset); !set) { return set; }
    //
    // 오류: 이름이 비었거나 offset이 유한한 단위 회전 변환이 아니면 InvalidArgument, 할당 실패.
    // 실패하면 그대로다. 자세를 계산할 버퍼를 잡지 못한 것은 오류가 아니다. Warning을 남기고 다음
    // Tick이 다시 계산한다.
    Result<void> SetPreviewBoneOffset(Name bone, const Transform& offset) noexcept;
    // 목록을 통째로 바꾼다. 여러 본을 함께 끌거나 실행 취소로 되돌릴 때 자세를 한 번만 계산한다.
    // 오류: SetPreviewBoneOffset과 같고, 같은 본이 두 번 있으면 InvalidArgument다.
    Result<void> SetPreviewBoneOffsets(Span<const PreviewBoneOffset> offsets) noexcept;
    // 지금 목록이다(넣은 순서). 목록을 바꾸면 무효다.
    Span<const PreviewBoneOffset> PreviewBoneOffsets() const noexcept;
    // 본의 값이다. 넣지 않았으면 비었다(UE FindModifiedBone).
    Optional<Transform> FindPreviewBoneOffset(Name bone) const noexcept;
    // 옮기지 않았을 때의 본 자리다(component 공간). 부모를 옮겼으면 그것은 들어 있다. gizmo와 숫자
    // 칸이 새 offset을 셈하는 기준이다: 본의 변환 = offset × 기준. 메시를 로드하지 않았거나 메시에
    // 없는 본이면 비었다.
    //
    // 사용 예(본을 component 공간의 wanted로 옮기는 값):
    //   const Optional<Transform> base = mesh.FindPreviewBoneBase(headName);
    //   if (base) { offset = wanted.RelativeToDiscardShear(*base); }
    Optional<Transform> FindPreviewBoneBase(Name bone) const noexcept;
    // 본의 값을 빼고 자세를 다시 계산한다(UE RemoveBoneModification). 있었으면 참이다.
    bool RemovePreviewBoneOffset(Name bone) noexcept;
    // 모두 뺀다(UE ResetModifiedBone).
    void ClearPreviewBoneOffsets() noexcept;

    // --- 가산 블렌드의 미리 보기 바탕(Docs/Design/AnimationBlend 10.7절 — UE PreviewBasePose) ---

    // 단일 재생이 가산 블렌드이면 참조 pose 대신 clip의 자세에 더해 보인다. 비어 있는 참조를 주면
    // 참조 pose로 돌아간다. 바탕은 재생 배율로 반복하고, 이벤트와 root motion은 내지 않는다. 단일
    // 재생의 에셋을 바꿔도 남고, 가산 블렌드가 아니면 쓰지 않는다. 저장하지 않는다. 로드하는
    // 동안에는 전의 바탕을 그대로 쓴다. 로드하지 못했거나 메시와 스켈레톤이 다르거나 가산인
    // 클립이면 Warning을 내고 참조 pose를 쓴다.
    //
    // 사용 예:
    //   if (auto set = mesh.SetPreviewBaseClip(blend.previewBaseClip); !set) { return set; }
    //   // 프레임마다
    //   if (mesh.PreviewBaseState() == PreviewBaseClipState::Failed) { ShowBaseWarning(); }
    //
    // 오류: 잘못된 soft 참조 InvalidArgument, 할당 실패. 실패하면 그대로다. 참조를 받은 뒤에 로드를
    // 요청하지 못하면 오류가 아니라 Failed다. 같은 클립을 다시 주면 다시 해 본다.
    Result<void> SetPreviewBaseClip(const SoftObjectRef<AnimationClip>& clip) noexcept;
    PreviewBaseClipState PreviewBaseState() const noexcept;
    // 지금 쓰는 바탕의 사본이다. 없으면 null이다. 새 클립을 로드하는 동안에는 전의 것이다.
    const AnimationClipShared* LoadedPreviewBaseClip() const noexcept;
    // 로드 통지가 바탕의 사본을 넣는다(시험도 부른다). 오류: requested가 마지막에 준 참조가
    // 아니거나 shared가 null이면 InvalidArgument. 그때 그대로다.
    Result<void> ApplyLoadedPreviewBaseClip(AssetId requested,
                                            SharedPtr<const AnimationClipShared> shared) noexcept;

    // --- 컴포지션의 미리 보기 슬롯(Docs/Design/AnimationComposition 13.15.3절) ---

    // slot 하나만 온몸에 보인다. slotLayers 대신 쓰고 저장하지 않는다. 컴포지션이 쓰는 다른 슬롯은
    // 보이지 않아도 알리지 않는다. 애니메이션 그래프를 재생하는 동안에는 slotLayers처럼 쓰지
    // 않는다. 빈 이름을 주면 slotLayers로 돌아간다. 다음 pose 평가부터 쓴다. slot은 World의 이름
    // 풀에 있는 이름이다. 오류: 할당 실패. 실패하면 그대로다.
    //
    // 사용 예(편집기에서 둘째 트랙만 보기):
    //   if (auto set = mesh.SetPreviewSlot(shared->tracks[1].slot); !set) { return set; }
    Result<void> SetPreviewSlot(Name slot) noexcept;
#endif

    // 컴포지션 재생의 상태가 바뀌었다(UE OnMontageStarted·OnMontageEnded 등). 이벤트는 clipEvent로
    // 온다.
    //
    // 사용 예: AnimationCompositionChange.h.
    ROCKS_PROPERTY(Category = "Animation", Params = "mesh,change")
    Event<WeakObjectRef<SkeletalMeshComponent>, const AnimationCompositionChange&>
        animationCompositionChanged;
    // 마지막 재생의 Ended를 낸 뒤 진행 중인 재생이 하나도 없다(UE OnAllMontageInstancesEnded).
    // 로드를 기다리는 재생은 세지 않는다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Animation", Params = "mesh")
    Event<WeakObjectRef<SkeletalMeshComponent>> allAnimationCompositionsEnded;

    // Sparks의 ClipEvent와 AnimationCompositionChanged다(6.11절). clipEvent와
    // animationCompositionChanged를 낸 바로 뒤에 이름을 문자열로 바꿔 낸다. Sparks 처리기는 다음
    // 스크립트 단계에 돈다. Sparks에 Name 타입이 없어 따로 둔다. C++ 코드는 원래 이벤트를 쓴다.
    ROCKS_PROPERTY(ScriptAssignable, ScriptName = "ClipEvent", Category = "Animation",
                   Params = "name,type,clipEvent")
    Event<const String&, const String&, const SkeletalMeshClipEvent&> scriptClipEvent;
    ROCKS_PROPERTY(ScriptAssignable, ScriptName = "AnimationCompositionChanged",
                   Category = "Animation", Params = "change,section")
    Event<const AnimationCompositionChange&, const String&> scriptAnimationCompositionChanged;

    // Sparks의 AnimationStateChanged다(Docs/Design/AnimationGraph 20.2절). animationStateChanged를
    // 낸 바로 뒤에 이름을 문자열로 바꿔 낸다. 규칙은 위의 두 이벤트와 같다.
    ROCKS_PROPERTY(ScriptAssignable, ScriptName = "AnimationStateChanged", Category = "Animation",
                   Params = "machine,previous,next")
    Event<const String&, const String&, const String&> scriptAnimationStateChanged;

    // --- 래그돌 물리 상태(Docs/Design/PhysicsModule 9.5절 — UE InitArticulated·Bodies) ---
    // GetPhysicsAsset() 사본의 body마다 장면 body를, constraint마다 장면 constraint를 만든다.
    // 상태가 생기고 지워질 때 componentPhysicsStateChanged가 나간다.

    // body 번호 없음 표지다(UE INDEX_NONE).
    static constexpr int32 NoPhysicsBody = -1;
    // constraint 번호 없음 표지다(UE INDEX_NONE).
    static constexpr int32 NoConstraintIndex = -1;

    // physics asset body 순 handle이다(물리 상태가 없으면 빈다). 뼈가 없거나 형상이 없어 만들지
    // 않은 body는 빈 handle이다.
    Span<const PhysicsBodyHandle> PhysicsBodies() const noexcept {
        return bodies_.View();
    }

    // 컴포넌트 질의는 physics asset body마다다(PhysicsModule 9.9.2절 PH9e3 — UE
    // GetAllPhysicsObjects). per-poly면 자기 삼각형 body 경로다(거짓).
    bool QueryBodies(Span<const PhysicsBodyHandle>& out) const noexcept override {
        if (EnablesPerPolyCollision()) {
            out = {};
            return false;
        }

        out = bodies_.View();
        return true;
    }

    // 뼈 body와 마지막으로 맞춘 컴포넌트 월드 위치·회전이다(PhysicsModule 11.3.3절 — 뼈 body 생성,
    // 뼈 자세를 body에 넘김, 루트 body를 따라 옮김 때 적는다).
    void BodyReferencePose(Vec3d& location, Quatd& rotation) const noexcept override {
        location = bodyReferenceLocation_;
        rotation = bodyReferenceRotation_;
    }

    // skeletal은 per-poly여도 뼈 body 종류다(PhysicsModule 11.4.2절 — UE 종류 검사).
    bool UsesBoneBodies() const noexcept override {
        return true;
    }

    // physics asset constraint 순 handle이다(만들지 않은 constraint는 빈 handle).
    Span<const PhysicsConstraintHandle> PhysicsConstraints() const noexcept {
        return constraints_.View();
    }

    // 루트 body 번호다(뼈 순서로 처음 body가 있는 뼈 — UE RootBodyData.BodyIndex). 물리 상태가
    // 없으면 NoPhysicsBody다.
    int32 RootBodyIndex() const noexcept {
        return rootBody_;
    }

    // body가 시뮬레이션하는지와 섞기 무게다(UE FBodyInstance IsInstanceSimulatingPhysics·
    // PhysicsBlendWeight — 9.1절 생성 규칙). 범위 밖이면 거짓·0이다. 이 컴포넌트가 서버가 위치를
    // 정하는 루트면(IsRootMovedByServer) 켜 두었어도 시뮬레이션하지 않는다.
    bool IsBodySimulating(int32 body) const noexcept;
    float BodyBlendWeight(int32 body) const noexcept;

    // 뼈 이름의 body handle이다(UE GetBodyInstance). None이면 루트 body다. 물리 상태·body가
    // 없으면 빈 handle이다.
    PhysicsBodyHandle GetBodyHandle(Name bone) const noexcept override;

    // 뼈 이름의 physics asset body 번호다(UE FindBodyIndex — 물리 상태와 상관없다). physics
    // asset이 없거나 그 뼈의 body가 없으면 NoPhysicsBody다.
    int32 BodyIndex(Name bone) const noexcept;

    // bone이거나 그 자손 뼈의 body마다 fn(bodyIndex, handle)을 body 번호 순으로 부르고 부른 수를
    // 돌려준다(UE ForEachBodyBelow). bone이 None이고 includeSelf이며 skipCustomType이 거짓이면 모든
    // body다(빈 handle 포함). 그 밖의 None·없는 뼈는 0이다. skipCustomType이면 physicsType이
    // Default가 아닌 body를 건너뛴다. 물리 상태가 없으면 Warning 뒤 0이다(모든 body 경로는
    // Warning 없이 0). fn은 이 컴포넌트의 물리 상태를 바꾸면 안 된다.
    //
    // 사용 예:
    //   mesh.ForEachBodyBelow(spine, true, false,
    //                         [&](int32 body, PhysicsBodyHandle handle) noexcept { ... });
    template <class Fn>
    int32 ForEachBodyBelow(Name bone, bool includeSelf, bool skipCustomType, Fn&& fn) const {
        const BodiesBelow below = BeginBodiesBelow(bone, includeSelf, skipCustomType);
        int32 count = 0;
        for (usize body = 0; below.active && body < bodies_.Size(); ++body) {
            if (IsBodyBelow(below, body)) {
                fn(static_cast<int32>(body), bodies_[body]);
                ++count;
            }
        }

        return count;
    }

    // 모든 body를 깨운다(UE WakeAllRigidBodies — 물리 상태가 없으면 무동작).
    void WakeAllRigidBodies() noexcept;

    // --- 일괄(9.5절 7 — PH9d3b, SkeletalMeshPhysicsBulk.cpp) ---
    //
    // UE USkeletalMeshComponent 같은 이름 함수다. bone 인자의 body 하나는 UE GetBodyInstance(bone)
    // 규칙(None이면 루트 body)이고, Below는 ForEachBodyBelow 규칙(skipCustomType 거짓)이다. 물리
    // 상태가 없으면 무동작·0·거짓이다(Below 경로는 ForEachBodyBelow의 Warning). 장면 효력은 장면
    // 규칙이다(힘·속도는 Dynamic body만).
    //
    // 사용 예:
    //   // 상체를 띄운다
    //   mesh.AddImpulseToAllBodiesBelow(Vec3d(0.0, 0.0, 300.0), spineName, true);
    //   mesh.SetAllPhysicsPosition(respawnPoint);   // 래그돌을 통째로 옮긴다
    //   if (!mesh.IsAnyRigidBodyAwake()) { ... }   // 래그돌이 멈췄다

    // bone body의 실행 값이다(UE GetBodyInstance(bone)의 값 읽기 — None이면 루트 body). 물리
    // 상태·body가 없으면 null이다. 포인터는 물리 상태를 다시 만들거나 body 값을 바꾸기 전까지만
    // 쓴다.
    //
    // 사용 예:
    //   if (const BodySettings* hand = mesh.GetBodyInstanceSettings(handName)) {
    //       const bool ccd = hand->continuousCollision;
    //   }
    const BodySettings* GetBodyInstanceSettings(Name bone = Name()) const noexcept;

    // handle 있는 모든 body를 재운다(UE PutAllRigidBodiesToSleep — 이벤트 없음).
    void PutAllRigidBodiesToSleep() noexcept;

    // 시뮬레이션 중이고 깨어 있는 body가 있는지다(UE IsAnyRigidBodyAwake — IsInstanceAwake는
    // Dynamic만 참이다).
    bool IsAnyRigidBodyAwake() const noexcept;

    // bone 아래 body마다 힘·충격량을 준다(UE AddForceToAllBodiesBelow·AddImpulseToAllBodiesBelow).
    // accelChange·velChange면 질량과 상관없다. bone None·includeSelf면 모든 body다.
    void AddForceToAllBodiesBelow(const Vec3d& force, Name bone = Name(), bool accelChange = false,
                                  bool includeSelf = true) noexcept;
    void AddImpulseToAllBodiesBelow(const Vec3d& impulse, Name bone = Name(),
                                    bool velChange = false, bool includeSelf = true) noexcept;

    // bone의 body가 있으면 그 아래 body마다 선속도(cm/s)를 넣는다(UE
    // SetAllBodiesBelowLinearVelocity).
    void SetAllBodiesBelowLinearVelocity(Name bone, const Vec3d& velocity,
                                         bool includeSelf = true) noexcept;

    // bone body의 선속도(cm/s)다(UE GetBoneLinearVelocity — body·handle이 없으면 0).
    Vec3d GetBoneLinearVelocity(Name bone) const noexcept;

    // bone 아래 body마다 물리를 끄거나 다시 켠다(UE SetAllBodiesBelowPhysicsDisabled —
    // PhysicsModule 9.9.5절 PH9e6b). 끈 body는 시뮬레이션·충돌·질의에서 빠지고(PhysicsScene::
    // SetBodyPhysicsDisabled — Static body는 끄지 않는다), 다시 켜면 그 body 뼈의 지금
    // 자세(component 공간 pose × 컴포넌트 월드 transform, scale은 body의 지금 값)로 순간이동하고
    // Dynamic은 깨어난다. 뼈가 없는 body는 옮기지 않는다. bone None·includeSelf면 모든 body다. 물리
    // 상태가 없으면 ForEachBodyBelow의 Warning 뒤 무동작이고, 장면 거부는 Warning이다. 물리 상태를
    // 다시 만들면 모든 body가 켜져 있다.
    //
    // 사용 예(팔을 잠시 뺐다가 애니메이션 자세로 되돌린다):
    //   mesh.SetAllBodiesBelowPhysicsDisabled(upperArm, true);
    //   ...
    //   mesh.SetAllBodiesBelowPhysicsDisabled(upperArm, false);
    void SetAllBodiesBelowPhysicsDisabled(Name bone, bool disabled,
                                          bool includeSelf = true) noexcept;

    // bone body가 장면에서 물리 꺼졌는지다(UE GetBodyInstance(bone)->IsPhysicsDisabled() 자리 —
    // None이면 루트 body). 물리 상태·body가 없거나 읽기가 실패하면 거짓이다.
    bool IsBodyPhysicsDisabled(Name bone) const noexcept;

    // handle 있는 모든 body의 선속도(cm/s)를 넣는다(addToCurrent면 더한다 — UE
    // SetAllPhysicsLinearVelocity).
    void SetAllPhysicsLinearVelocity(const Vec3d& velocity, bool addToCurrent = false) noexcept;

    // 루트 body가 있으면 handle 있는 모든 body의 각속도(rad/s·도/s, 월드 축)를 넣는다(UE
    // SetAllPhysicsAngularVelocityInRadians·InDegrees).
    void SetAllPhysicsAngularVelocityInRadians(const Vec3d& velocity,
                                               bool addToCurrent = false) noexcept;
    void SetAllPhysicsAngularVelocityInDegrees(const Vec3d& velocity,
                                               bool addToCurrent = false) noexcept;

    // 루트 body를 location(cm)으로 순간이동하고 다른 body에 같은 위치 차를 준 뒤 컴포넌트를 루트
    // body로 옮긴다(UE SetAllPhysicsPosition). 루트 body handle이 없으면 무동작이다. 오류 없음 —
    // 비유한 값은 Warning 뒤 무동작.
    void SetAllPhysicsPosition(const Vec3d& location) noexcept;

    // 루트 body 회전을 rotation으로 두고 다른 body 회전의 오른쪽에 inv(루트 회전) × rotation을
    // 곱한다(위치는 그대로 — UE SetAllPhysicsRotation). 그다음 컴포넌트를 루트 body로 옮긴다.
    // 비유한 값·영 quaternion은 Warning 뒤 무동작이다(정규화해 쓴다).
    void SetAllPhysicsRotation(const Quatd& rotation) noexcept;

    // 모든 body 회전 왼쪽에 deltaRotation을 곱하고 위치에 deltaLocation(cm)을 더한다(위치를 돌리지
    // 않는다 — UE ApplyDeltaToAllPhysicsTransforms). 그다음 컴포넌트를 루트 body로 옮긴다. 입력
    // 규칙은 SetAllPhysicsRotation과 같다.
    void ApplyDeltaToAllPhysicsTransforms(const Vec3d& deltaLocation,
                                          const Quatd& deltaRotation) noexcept;

    // handle 있는 body의 질량 배율을 scale로 둔다(UE SetAllMassScale). 비유한 값이면 Warning
    // InvalidBodyValue 뒤 무동작이다.
    void SetAllMassScale(float scale) noexcept;

    // handle 있는 body의 CCD를 바꾼다(UE SetAllUseCCD — 같은 값이면 그 body는 그대로).
    void SetAllUseCCD(bool useCcd) noexcept;

    // bone과 그 아래 body 질량(kg)의 합이다(UE GetTotalMassBelowBone — handle 없는 body는 0).
    float GetTotalMassBelowBone(Name bone) const noexcept;

    // bone body 하나의 중력을 바꾸고 읽는다(UE SetEnableBodyGravity·IsBodyGravityEnabled — 에셋
    // 값과 AND하지 않는다, 같은 값이면 무동작).
    void SetEnableBodyGravity(bool enable, Name bone) noexcept;
    bool IsBodyGravityEnabled(Name bone) const noexcept;

    // bone 아래 body마다 중력을 바꾼다(UE SetEnableGravityOnAllBodiesBelow).
    void SetEnableGravityOnAllBodiesBelow(bool enable, Name bone, bool includeSelf = true) noexcept;

    // --- 충돌 통지(9.5절 8 — PH9d3b) ---
    //
    // body 접촉 hit는 body 값과 컴포넌트 값(GetBodySettings().notifyRigidBodyCollision)이 모두
    // 참일 때다(UE BuildBodyFilterData). 그래서 아래 body 함수는 컴포넌트 값이 거짓이면 hit를 켜지
    // 못한다(UE와 같다). 둘을 함께 켜려면 SetAllBodiesNotifyRigidBodyCollision이다.
    //
    // 사용 예:
    //   mesh.SetAllBodiesNotifyRigidBodyCollision(true);   // 모든 뼈 body가 hit를 낸다
    //   mesh.SetBodyNotifyRigidBodyCollision(false, handName);   // 손만 끈다

    // 모든 body 값을 바꾼다(UE USkeletalMeshComponent::SetNotifyRigidBodyCollision — 컴포넌트 값은
    // 그대로).
    void SetNotifyRigidBodyCollision(bool notify) noexcept override;

    // bone body 하나의 값을 바꾼다(UE SetBodyNotifyRigidBodyCollision — None이면 루트 body).
    void SetBodyNotifyRigidBodyCollision(bool notify, Name bone = Name()) noexcept;

    // bone 아래 body 값을 바꾼다(UE SetNotifyRigidBodyCollisionBelow).
    void SetNotifyRigidBodyCollisionBelow(bool notify, Name bone = Name(),
                                          bool includeSelf = true) noexcept;

    // 컴포넌트 값과 모든 body 값을 바꾼다(UE SetAllBodiesNotifyRigidBodyCollision).
    void SetAllBodiesNotifyRigidBodyCollision(bool notify) noexcept;

    // --- constraint(9.5절 9 — PH9d3c, SkeletalMeshPhysicsConstraints.cpp) ---
    //
    // UE USkeletalMeshComponent 같은 이름 함수다. joint은 constraint 이름(UE JointName — 보통 자식
    // 뼈 이름)이다. constraint 번호는 physics asset 순이다. 장면 constraint가 없는 칸(두 body 중
    // 하나가 없음, BreakConstraint로 끊음)은 UE terminated다.
    //
    // 사용 예:
    //   mesh.SetConstraintProfileForAll(limpName);   // 모든 관절을 늘어진 프로필로
    //   float swing1 = 0.0f, twist = 0.0f, swing2 = 0.0f;
    //   if (mesh.GetCurrentJointAngles(elbowName, swing1, twist, swing2) && twist > 90.0f) {
    //       mesh.BreakConstraint(hitImpulse, hitLocation, elbowName);   // 팔이 떨어진다
    //   }

    // joint 이름 constraint 번호다(UE FindConstraintIndex — physics asset 사본에서 찾으므로 물리
    // 상태가 없어도 된다). 없거나 사본이 없으면 NoConstraintIndex다.
    int32 FindConstraintIndex(Name joint) const noexcept;

    // index constraint의 자식 뼈 이름이다(UE FindConstraintBoneName). 범위 밖이면 None이다.
    Name FindConstraintBoneName(int32 index) const noexcept;

    // index constraint instance의 지금 프로필 값이다(UE GetConstraintInstanceByIndex의
    // ProfileInstance 읽기 — 선형 한계는 scale 전 값). 물리 상태가 없거나 범위 밖이면 null이다.
    // 포인터는 물리 상태를 다시 만들거나 constraint 값을 바꾸기 전까지만 쓴다.
    const ConstraintProfileValues* GetConstraintInstanceValues(int32 index) const noexcept;

    // joint constraint의 지금 각(도)을 쓴다(UE GetCurrentJointAngles). 장면 constraint가 없으면
    // 0이다. 물리 상태가 없거나 이름이 없으면 거짓이고 값을 바꾸지 않는다. 장면 읽기가 실패하면
    // Warning 뒤 거짓이다.
    bool GetCurrentJointAngles(Name joint, float& swing1Degrees, float& twistDegrees,
                               float& swing2Degrees) const noexcept;

    // joint constraint의 각 한계(도)를 바꾼다(UE SetAngularLimits — 0이면 Locked, 180 이상이면
    // Free, 아니면 Limited). UE처럼 자식 body가 시뮬레이션 중이면 다시 켠다(그 body 무게 1).
    // 물리 상태·이름·장면 constraint가 없으면 무동작 성공이다. 끊긴 constraint는 값만 둔다.
    // 오류: 음수·비유한 각(InvalidArgument), 장면 거부(그 오류 — 값은 그대로).
    Result<void> SetAngularLimits(Name joint, float swing1Degrees, float twistDegrees,
                                  float swing2Degrees) noexcept;

    // joint constraint를 끊는다(UE BreakConstraint): 자식 body를 시뮬레이션으로 켜고 장면
    // constraint를 지운 뒤, 장면 constraint가 없는 모든 constraint의 자식 뼈와 그 아래 body를
    // 시뮬레이션으로 켜고 그 body 뼈 constraint의 drive를 끈다(Slerp drive는 그대로 — UE). 마지막에
    // joint 이름 뼈 body의 location(월드 cm)에 impulse(kg·cm/s)를 준다. 이미 끊었거나 없으면
    // 무동작이다. constraintBroken은 내지 않는다(UE).
    void BreakConstraint(const Vec3d& impulse, const Vec3d& location, Name joint) noexcept;

    // joint constraint에 프로필 값을 넣는다(UE SetConstraintProfile — None이면 기본 값, 이름이
    // 없으면 defaultIfNotFound일 때만 기본 값). 선형 한계에 생성 scale을 곱한다. 끊긴
    // constraint는 값만 둔다. 장면이 거부하면 Warning이다.
    void SetConstraintProfile(Name joint, Name profile, bool defaultIfNotFound = false) noexcept;

    // 모든 constraint에 같은 규칙으로 프로필을 넣는다(UE SetConstraintProfileForAll).
    void SetConstraintProfileForAll(Name profile, bool defaultIfNotFound = false) noexcept;

    // --- joint motor(9.9.4절 PH9e5 — SkeletalMeshPhysicsMotors.cpp) ---
    //
    // UE USkeletalMeshComponent 같은 이름 함수다. 물리 상태의 constraint instance 값을 바꾸고
    // 끊기지 않은 장면 constraint에 넣는다(끊긴 것은 값만). 물리 상태가 없으면 무동작이다.
    // skipCustom이면 자식 뼈 body의 physicsType이 Default가 아닌 constraint를 건너뛴다(body가
    // 없으면 건너뛰지 않는다).
    //
    // 사용 예(애니메이션을 따르는 근육 래그돌):
    //   mesh.SetUpdateJointsFromAnimation(true);
    //   mesh.SetAllMotorsAngularPositionDrive(true, true);   // swing·twist(와 slerp) 자세 drive
    //   (void)mesh.SetAllMotorsAngularDriveParams(5000.0f, 100.0f, 0.0f);
    //   mesh.SetSimulatePhysics(true);   // 이제 매 pose tick 애니메이션 자세를 motor가 쫓는다

    // 애니메이션 local 회전을 각 자세 drive 목표로 넣는다(UE UpdateRBJointMotors — 9.9.4절 규칙).
    // updateJointsFromAnimation이 거짓이면 무동작이다. pose tick이 애니메이션 갱신 뒤 부른다.
    void UpdateRBJointMotors() noexcept;

    // 모든 constraint의 각 자세 drive를 켜거나 끈다(UE SetAllMotorsAngularPositionDrive): twist·
    // swing 표지는 그대로, slerp는 twist || swing이다.
    void SetAllMotorsAngularPositionDrive(bool enableSwing, bool enableTwist,
                                          bool skipCustomPhysicsType = false) noexcept;

    // 같은 규칙으로 각 속도 drive를 켜거나 끈다(UE SetAllMotorsAngularVelocityDrive).
    void SetAllMotorsAngularVelocityDrive(bool enableSwing, bool enableTwist,
                                          bool skipCustomPhysicsType = false) noexcept;

    // 모든 constraint의 twist·swing·slerp drive에 같은 stiffness·damping·최대 힘(0이면 무제한)을
    // 둔다(UE SetAllMotorsAngularDriveParams — 값 뜻은 ConstraintDrive). 오류: 음수·비유한
    // 값(InvalidArgument — 아무것도 바꾸지 않는다).
    Result<void> SetAllMotorsAngularDriveParams(float spring, float damping, float forceLimit,
                                                bool skipCustomPhysicsType = false) noexcept;

    // 자식 뼈가 bones에 있는 constraint의 각 자세 drive를 위 규칙으로 둔다(UE
    // SetNamedMotorsAngularPositionDrive). complement면 나머지 constraint에 반대 값(twist·swing은
    // 각각 반대, slerp는 !(twist || swing))을 둔다.
    void SetNamedMotorsAngularPositionDrive(bool enableSwing, bool enableTwist,
                                            Span<const Name> bones,
                                            bool setOtherBodiesToComplement = false) noexcept;

    // 같은 규칙으로 각 속도 drive를 둔다(UE SetNamedMotorsAngularVelocityDrive).
    void SetNamedMotorsAngularVelocityDrive(bool enableSwing, bool enableTwist,
                                            Span<const Name> bones,
                                            bool setOtherBodiesToComplement = false) noexcept;

    // --- 시뮬레이션 전환·무게·섞기(9.5절 3·4·6 — PH9d2, SkeletalMeshPhysicsBlend.cpp) ---

    // 컴포넌트 simulatePhysics를 바꾸고 섞기(blendPhysics)를 같은 값으로 둔 뒤 Default body만
    // 전환한다(UE USkeletalMeshComponent::SetSimulatePhysics). 부모에서 떼지 않는다. body 전환은
    // 표지와 무게(켜면 1, 끄면 0)를 함께 바꾸고 Kinematic ↔ Dynamic으로 옮긴다(켜면 startAwake일 때
    // 깨운다). Static·Stationary 컴포넌트에서 켜면 Warning SimulateOnStaticBody 뒤 body는 그대로다.
    //
    // 사용 예:
    //   mesh.SetSimulatePhysics(true);   // 래그돌 — 다음 고정 스텝부터 쓰러진다
    void SetSimulatePhysics(bool simulate) noexcept override;

    // 루트 body가 시뮬레이션하는지다(UE GetBodyInstance() — 루트 body, 9.5절 8).
    bool IsSimulatingPhysics() const noexcept override;

    // --- PrimitiveComponent 경로(9.5절 8 — PH9d3a, SkeletalMeshPhysicsBodies.cpp) ---
    //
    // 컴포넌트 단위 body API(힘·속도·깨움·body 값 setter·getter)는 루트 body로 간다(UE
    // GetBodyInstance()). 아래는 UE가 모든 body로 넓히는 재정의다.
    //
    // 사용 예:
    //   if (mesh.IsSimulatingPhysics()) {
    //       mesh.AddImpulse(push * mesh.GetMass());   // 루트 body에 준다
    //   }
    //   mesh.AddRadialImpulse(blast, 500.0, 300.0, RadialFalloff::Constant);   // 모든 body

    // handle이 있는 body 질량(kg)의 합이다(UE USkeletalMeshComponent::GetMass — 경고 없음).
    float GetMass() const noexcept override;

    // 시뮬레이션 중인 body마다 radial 충격량을 준다(UE). velocityChange면 strength 그대로, 아니면
    // strength × body 질량 ÷ 전체 질량이라 모든 body가 같은 속도 변화를 받는다.
    // ignoreRadialImpulse면 무시한다.
    void AddRadialImpulse(const Vec3d& origin, double radius, double strength,
                          RadialFalloff falloff, bool velocityChange = false) noexcept override;

    // AddRadialImpulse와 같은 나눔으로 radial 힘을 준다(UE). ignoreRadialForce면 무시한다.
    void AddRadialForce(const Vec3d& origin, double radius, double strength, RadialFalloff falloff,
                        bool accelerationChange = false) noexcept override;

    // 컴포넌트 값을 바꾸고 body마다 (enable && 에셋 body 중력)을 넣는다(UE — 에셋에서 끈 body는
    // 켜지지 않는다). 값이 바뀐 body만 장면에 넣는다.
    void SetEnableGravity(bool enable) noexcept override;

    // 컴포넌트 값이다(UE USkeletalMeshComponent::IsGravityEnabled — body 값이 아니다).
    bool IsGravityEnabled() const noexcept override;

    // 모든 body를 종류와 상관없이 전환한다(UE SetAllBodiesSimulatePhysics).
    void SetAllBodiesSimulatePhysics(bool simulate) noexcept;

    // bone(includeSelf면 그 뼈 포함) 아래 body를 전환한다(UE SetAllBodiesBelowSimulatePhysics —
    // 찾기 규칙은 ForEachBodyBelow).
    //
    // 사용 예:
    //   mesh.SetAllBodiesBelowSimulatePhysics(upperArmName, true);   // 팔만 늘어뜨린다
    void SetAllBodiesBelowSimulatePhysics(Name bone, bool simulate,
                                          bool includeSelf = true) noexcept;

    // bone의 body 하나를 전환한다(UE SetBodySimulatePhysics — None이면 루트 body). 없으면 무동작.
    void SetBodySimulatePhysics(Name bone, bool simulate) noexcept;

    // 컴포넌트 충돌에 물리가 있으면 Default가 아닌 body를 종류대로(Simulated는 켬, Kinematic은 끔)
    // 되돌린다(UE ResetAllBodiesSimulatePhysics).
    void ResetAllBodiesSimulatePhysics() noexcept;

    // 물리 섞기 무게(9.1절 "무게" 행 — UE SetPhysicsBlendWeight). weight > 0과 시뮬레이션 여부가
    // 다르면 SetSimulatePhysics를 부르고, weight < 1이면 blendPhysics를 끄고 Default body 무게를
    // weight로 둔다. 오류: 비유한 weight(InvalidArgument — 상태 그대로).
    //
    // 사용 예:
    //   (void)mesh.SetPhysicsBlendWeight(0.5f);   // 애니메이션과 물리를 반씩
    Result<void> SetPhysicsBlendWeight(float weight) noexcept;

    // 모든 body(skipCustomType이면 Default만)의 무게를 weight로 두고 blendPhysics를 끈다(UE
    // SetAllBodiesPhysicsBlendWeight). 오류: 비유한 weight(InvalidArgument).
    Result<void> SetAllBodiesPhysicsBlendWeight(float weight, bool skipCustomType = false) noexcept;

    // bone 아래 body의 무게를 weight로 둔다. 하나라도 찾으면 blendPhysics를 끈다(UE
    // SetAllBodiesBelowPhysicsBlendWeight). 오류: 비유한 weight(InvalidArgument).
    Result<void> SetAllBodiesBelowPhysicsBlendWeight(Name bone, float weight,
                                                     bool skipCustomType = false,
                                                     bool includeSelf = true) noexcept;

    // bone과 그 아래 body의 무게에 weight를 더한다(1에서 자른다 — UE
    // AccumulateAllBodiesBelowPhysicsBlendWeight). 하나라도 찾으면 blendPhysics를 끈다. 오류:
    // 비유한 weight(InvalidArgument).
    Result<void> AccumulateAllBodiesBelowPhysicsBlendWeight(Name bone, float weight,
                                                            bool skipCustomType = false) noexcept;

    // body 무게와 상관없이 모든 body를 물리 값으로 쓸지다(UE
    // bBlendPhysics·SetEnablePhysicsBlending).
    void SetEnablePhysicsBlending(bool enable) noexcept;

    bool IsPhysicsBlendingEnabled() const noexcept {
        return blendPhysics_;
    }

    // end physics에서 섞을지다(UE ShouldBlendPhysicsBones): body가 있고, 컴포넌트 충돌에 물리가
    // 있고, blendPhysics이거나 무게 > 0인 body가 있다.
    bool ShouldBlendPhysicsBones() const noexcept;

    // end physics 콜백에 등록돼 있는지다(9.5절 6 — 루트 body 시뮬레이션·깨어 있음 또는 섞기 필요).
    bool IsEndPhysicsRegistered() const noexcept {
        return endPhysicsRegistered_;
    }

    // 섞기 전 component 공간 pose다(UE BoneSpaceTransforms에서 만든 애니메이션 pose — CM14 목표가
    // 읽는다). 섞기 결과가 올라가 있으면 잡아 둔 애니메이션 pose, 아니면 지금 pose다. 길이는 뼈
    // 수(사본이 없으면 빈다). pose가 바뀌면 무효다.
    Span<const Transform3f> AnimationComponentPose() const noexcept;

    // 지금 보이는 자세와 커브다. 다른 메시가 이 메시를 따라갈 때 읽는다(Docs/Design/PoseRetarget
    // 5.3절). leader pose를 받는 메시면 받은 자세와 leader의 커브다. 물리와 섞었으면 섞은 뒤의
    // 자세다. 자세를 다시 쓰거나 메시가 바뀌면 무효다.
    //
    //   const SkeletalMeshPoseView body = mesh.PoseView();
    //   if (body.IsReady()) { Follow(body.mesh->bones, body.component); }
    SkeletalMeshPoseView PoseView() const noexcept;

    // 지금 보이는 자세의 애니메이션 속성을 읽는다(Docs/Design/AnimationRuntime 10.5절). 후처리까지
    // 끝난 것이고, 섞은 값이다. 없으면 nullptr이다. 이름과 타입이 모두 맞아야 한다. 다른 메시의
    // 자세를 따르는 메시(LeaderPoseComponent)에는 없으므로 그 메시에 묻는다. LOD에서 빠진 본의
    // 속성은 없다. 늘 필요한 값은 뿌리 본에 둔다.
    //
    //   if (const auto* step = mesh.FindAnimationAttribute(hand, comboStep,
    //                                                      AnimationAttributeType::Int)) {
    //       PlayCombo(step->Get<int32>());
    //   }
    //
    // 수명: Tick, 재생의 시작과 정지, 등록 해제, 메시의 변경 뒤에는 무효다. 나중에 쓸 값은 바로
    // 복사한다. 스레드: World의 게임 스레드 전용이다.
    const AnimationAttributeValue* FindAnimationAttribute(
        Name bone, Name attribute, AnimationAttributeType type,
        AnimationAttributeLookup lookup = AnimationAttributeLookup::BoneOnly) const noexcept;

    // AnimationComponentPose의 부모 상대 local pose를 out에 쓴다(UE GetBoneSpaceTransforms). 오류:
    // out 길이가 뼈 수와 다름(InvalidArgument).
    Result<void> AnimationLocalPose(Span<Transform3f> out) const noexcept;

    // teleport 이동(MoveOptions::teleport ≠ None)이 끝나면 낸다(UE OnSkelMeshPhysicsTeleported —
    // 움직임 없는 이동 포함, 9.5절 10). PhysicalAnimationComponent가 목표를 다시 잡는다.
    //
    // 사용 예:
    //   (void)mesh.physicsTeleported.TryAddLambda(
    //       [](WeakObjectRef<SkeletalMeshComponent> source) noexcept { ... });
    ROCKS_PROPERTY(Category = "Physics", Params = "mesh")
    Event<WeakObjectRef<SkeletalMeshComponent>> physicsTeleported;

    // 물리 장면이 래그돌 constraint를 끊었다(UE OnConstraintBroken — 9.5절 9). constraintIndex는
    // physics asset 순 번호다. BreakConstraint는 내지 않는다. 결과 반영 중 자세 반영 전에 나며
    // 받는 쪽은 컴포넌트 API를 불러도 된다.
    //
    // 사용 예:
    //   (void)mesh.constraintBroken.TryAddLambda(
    //       [](WeakObjectRef<SkeletalMeshComponent> source, int32 index) noexcept { ... });
    ROCKS_PROPERTY(Category = "Physics", Params = "mesh,constraintIndex")
    Event<WeakObjectRef<SkeletalMeshComponent>, int32> constraintBroken;

protected:
    // 등록 때 단일 노드 조건이면 시작한다(클립 요청). 기반 등록이 먼저다.
    Result<void> OnRegister() noexcept override;
    // 단일 노드를 끝내고(클립 요청·사본을 놓는다) 기반 해제를 한다.
    void OnUnregister() noexcept override;
    // pose를 주는 컴포넌트를 새 객체로 옮긴다.
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;
    // 메시 사본이 바뀌면 binding을 다시 만들고 진행 중인 컴포지션 재생을 끝낸다.
    void OnSkinnedMeshChanged() noexcept override;
    // 끝난 컴포지션 재생을 알리고 메시를 기다리던 재생을 시작한다.
    void OnSkinnedMeshSettled() noexcept override;
    // 메시를 기다리던 컴포지션 재생을 끝낸다.
    void OnSkinnedMeshLoadFailed() noexcept override;
    // 천 시작 항목(ClothStartTickFunction)이다(UE TickClothing — 13.3.7절): 진행·되돌림.
    void OnTickFunction(uint8 function, const TickContext& context) noexcept override;
    // 시작 처리의 주 Tick 등록 뒤 천 항목 등록을 판정한다(UE RegisterComponentTickFunctions).
    void OnRegisterTickFunctions() noexcept override;
    // 주 Tick을 끄면 천 항목을 해제한다(UE SetComponentTickEnabled — SMC:748–758). 켜면 다음 주
    // Tick이 다시 판정한다.
    void OnTickEnabledChanged(bool enabled) noexcept override;
    // physics asset이 바뀌면 body override 요청을 맞추고(9.9.12절 PH9e13b) 필요 본을 다시 만들게
    // 한다.
    void OnPhysicsAssetChanged() noexcept override;
    // 지금 LOD에 천이 있으면 그 LOD의 필요 본과 천 충돌체의 본이다(UE UChaosClothComponent::
    // GetAdditionalRequiredBonesForLeader).
    Result<void> AppendRequiredBonesForLeader(Array<uint16>& bones) const noexcept override;
    // 편집과 undo 뒤 단일 노드·천을 지금 값으로 맞춘다(38.15절).
    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    // 다음 Tick 한 번에 pose를 어떻게 할지 정한다(Docs/Design/AnimationBudget 2.4절). 부르지 않은
    // Tick은 매번 계산한다. 시간, 이벤트, root motion은 늘 진행한다. 물리로 섞는 동안과 leader를
    // 따르는 동안에는 쓰지 않고 버린다. 메시나 LOD가 바뀐 뒤처럼 이어 갈 pose가 없으면 step과
    // 상관없이 바로 계산한다. 계약(ROCKS_ASSERT): step.IsValid(). 사용 예는 PoseUpdateStep에 있다.
    void SetPoseUpdateStep(const PoseUpdateStep& step) noexcept;

    // OnTick 가운데 물리 섞기와 천을 뺀 것이다: LOD, 진행, 평가, 이벤트, skinning.
    // AdvanceInEditor도 쓴다.
    void TickSkeletalPose(const TickContext& context) noexcept;
    // 단일 노드면 시간을 진행하고 pose·커브를 평가한다(38.10절 CM7e2).
    void OnPoseTick(const TickContext& context) noexcept override;
    // 이동이 시간을 진행한 뒤에 leader를 따르게 됐으면 그때 남은 이벤트와 통지를 낸다.
    void OnFollowerTick() noexcept override;
    // 걸거나 떼면 앞서 계산한 자기 pose는 보이는 pose가 아니다.
    void OnLeaderPoseChanged() noexcept override;
    void OnLeaderPoseSettled() noexcept override;
    // 메시 참조가 바뀌면 morph override를 비우고, enableAnimation이면 단일 노드를 저장 값으로 다시
    // 시작한다.
    void OnSkinnedAssetReferenceChanged() noexcept override;
    // 래그돌 물리 상태(SkeletalMeshPhysics.cpp — 9.5절 1·2)다. 자기 bodyHandle_은 쓰지 않는다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    // end physics(9.5절 6): 루트 이동 → 섞기 → 마무리(skinning·bounds·소켓·overlap·follower).
    void OnEndPhysics() noexcept override;
    // transform이 바뀌면 애니메이션 pose로 body를 옮긴다(UE OnUpdateTransform —
    // UpdateKinematicBonesToAnim, 결과 반영·skipPhysicsMove 이동은 건너뛴다).
    void OnTransformUpdated() noexcept override;
    // teleport 이동이면 physicsTeleported를 낸다.
    void OnMoveCompleted(TeleportMode teleport) noexcept override;
    // Tick 앞에서 정한 값이다: 섞기가 있고 end physics에 등록돼 있으면 skinning·bounds·소켓 통지를
    // end physics 마무리로 미룬다(UE PostAnimEvaluation이 FinalizeAnimationUpdate를 미룸).
    bool DefersSkinningRefresh() const noexcept override {
        return poseFinalizeDeferred_;
    }

    // 사본이 바뀌면 섞기 전 애니메이션 pose를 버린다(옛 메시 pose를 새 pose 위에 되돌리지 않는다).
    void OnPoseStateReset() noexcept override;

    // 컴포넌트 단위 body API의 대상은 루트 body와 그 실행 값이다(9.5절 8). 루트 body handle이
    // 없으면(물리 상태 없음 포함) 빈 handle·null이다.
    PhysicsBodyHandle RootPhysicsBody() const noexcept override;
    BodySettings* RootBodySettings() noexcept override;
    const BodySettings* RootBodySettings() const noexcept override;
    // 충돌 값이 바뀌면 body마다 생성 규칙(9.5절 1 — body 응답 Disabled면 Ignore·PhysicsOnly)의
    // 필터를 넣는다(UE OnComponentCollisionSettingsChanged — PH9d3b).
    void PushBodyCollision() noexcept override;
    // 실효 재질이 바뀌면 body마다 생성 규칙의 재질(ArticulatedBodyMaterial)을 넣는다(UE
    // SetPhysMaterialOverride → UpdatePhysicalMaterials — PH9d3b).
    void OnBodyMaterialRefreshed() noexcept override;
    // 슬롯 머티리얼이 바뀌어 대체 재질(슬롯 0)이 바뀌면 그것을 따르는 뼈 body에 접촉 값을 넣는다
    // (밀도·질량 거듭제곱은 body에 들어간 값 — 9.9.12절 PH9e13a, UE는 루트 body만).
    void OnBodyContactMaterialRefreshed() noexcept override;
    // physics asset body index의 실효 재질이다(UE GetSimplePhysicalMaterial — 9.9.12절): body
    // override(받은 값 — PH9e13b) → 컴포넌트 override → body 재질(source가 있을 때) → 대체
    // 재질(슬롯 0) → 기본.
    BodyMaterial ArticulatedBodyMaterial(const PhysicsAssetBodyShared& body,
                                         usize index) const noexcept;
    // body override 요청(SkeletalMeshBodyOverrides.cpp — 9.9.12절 PH9e13b)이다. Sync는 등록 중
    // 지금 physics asset 사본이 요청한 사본과 다르면 옛 요청을 놓고 새로 요청한다(등록 밖이면
    // 놓기만). OnRegister는 isRegistering으로 부른다. BodyOverrideMaterial은 body index의 받은
    // 값이다(없거나 대기·실패면 nullptr).
    void SyncBodyOverrides(bool isRegistering = false) noexcept;
    void ReleaseBodyOverrides() noexcept;
    const BodyMaterial* BodyOverrideMaterial(usize body) const noexcept;
    static void OnBodyOverrideReady(const ComponentAssetReady& ready) noexcept;
    // weld 루트 찾기는 여기서 멈춘다(UE GetRootWelded — skeletal GetBodyInstance(socket)). socket을
    // 뼈 이름, 없으면 메시 socket의 뼈로 풀고 그 body handle과 시뮬레이션 여부를 쓴다. 뼈 body
    // 칸은 있는데 handle이 비었으면(UE 무효 body) 거짓이다(PH9d3c).
    bool StopsWeldRootSearch(StringView socket, PhysicsBodyHandle& boneBody,
                             bool& boneSimulating) const noexcept override;
    // 자기 뼈 body면 그 장면 자세(위치·회전)와 생성 scale이다(UE GetUnrealWorldTransform +
    // Scale3D — 9.9.7절 PH9e8a). 자기 body가 아니거나 장면 읽기가 실패하면 기반 값이다.
    Transform WeldTargetWorldTransform(PhysicsBodyHandle body) const noexcept override;
    // 자기 뼈 body면 그 body 실행 값이다(UE WeldParent BodyInstance — 9.9.7절 PH9e8b). 아니면
    // null이다.
    BodySettings* WeldBodySettings(PhysicsBodyHandle body) noexcept override;
    const BodySettings* WeldBodySettings(PhysicsBodyHandle body) const noexcept override;
    // 루트가 아닌 mesh의 래그돌은 배치를 서버에서 받아도 돈다.
    bool ServerHoldsBodies() const noexcept override {
        return IsRootMovedByServer();
    }

    // per-poly 모드(SkeletalMeshPerPolyPhysics.cpp — 9.9.1절 PH9e2b2)의 body 형상(쉬는 자세
    // deformable 삼각형 원소 하나, complex-as-simple — UE GetBodySetup), 삼각형 재질(슬롯 물리
    // 재질 — UE GetComplexPhysicalMaterials), 대체 재질(슬롯 0 — UE GetSimplePhysicalMaterial)이다.
    // per-poly 모드가 아니거나 원천이 없으면 기반 값이다.
    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override;
    Result<void> BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept override;
    BodyMaterial FallbackBodyMaterial() const noexcept override;
    // per-poly 모드면 weld하지 않고 Warning PerPolyWeldUnsupported를 남긴다(컴포넌트마다 한 번 —
    // 9.8절 차이).
    bool AllowsWeldToParent() noexcept override;
    // per-poly 모드면 transform 따라가기로 body를 옮기지 않고(UE SkipPhysicsUpdate) body 결과를
    // 컴포넌트에 되돌리지 않는다(UE GetBodyInstance null).
    bool CouplesTransformWithBody() const noexcept override;
    // 뼈 body마다 운동 종류를 다시 정한다. SetSimulatePhysics처럼 부모에서 떼지 않는다.
    void OnMovedByServerChanged() noexcept override;
    // 그래프가 붙은 부모의 자세를 읽어서 건 Tick의 선행을 놓는다.
    void OnDetachingFromParent() noexcept override;

private:
    // 이벤트를 내고 로드 통지를 받는다(Docs/Design/AnimationComposition 6.9절).
    friend class SkeletalMeshAnimationCompositions;

    // ForEachBodyBelow의 판정 값이다.
    struct BodiesBelow {
        bool active = false;
        bool all = false;
        int32 bone = -1;
        bool includeSelf = false;
        bool skipCustomType = false;
    };

    BodiesBelow BeginBodiesBelow(Name bone, bool includeSelf, bool skipCustomType) const noexcept;
    bool IsBodyBelow(const BodiesBelow& below, usize body) const noexcept;
    // body 하나를 전환한다(UE SetInstanceSimulatePhysics(b, false, true) — 표지·무게·운동 종류).
    void SetBodySimulate(usize body, bool simulate) noexcept;
    // 켜 둔 값이다. 서버가 위치를 정하는 동안에도 남는다. body가 없으면 거짓이다.
    bool IsBodySetToSimulate(int32 body) const noexcept;
    // body 전환을 해도 되는지다. Movable이 아닌 컴포넌트에서 켜기는 Warning
    // SimulateOnStaticBody 뒤 거짓이다(9.8절 — 전환 함수마다 한 번).
    bool AllowsBodySimulation(bool simulate) const noexcept;
    // 컴포넌트 실효 충돌에 물리가 있는지다(UE CollisionEnabledHasPhysics(GetCollisionEnabled())).
    bool CollisionHasPhysics() const noexcept;
    // 루트 body 장면 자세 기준 컴포넌트 transform을 다시 잰다(UE SetRootBodyIndex).
    void MeasureTransformToRoot() noexcept;
    // 시뮬레이션 중인 body마다 radial 충격량·힘을 질량 비례로 나눠 준다(UE AddRadialImpulse·
    // AddRadialForce의 공통 몫). force.strength는 컴포넌트 전체 세기다.
    void ApplyRadialToBodies(const BodyForce& force) noexcept;
    // bone body 번호다(UE GetBodyInstance(bone) — None이면 루트 body). 실행 값 범위 밖(물리 상태
    // 없음 포함)이면 NoPhysicsBody다.
    int32 BodyInstanceIndex(Name bone) const noexcept;
    // body 하나의 접촉 통지 실행 값을 notify && 컴포넌트 값으로 두고 바뀌면 장면에 넣는다.
    void SetBodyNotifyValue(usize body, bool notify) noexcept;
    // body 하나의 중력 실행 값을 바꾸고 바뀌면 장면에 넣는다(UE FBodyInstance::SetEnableGravity).
    void SetBodyGravityValue(usize body, bool enable) noexcept;
    // 장면 constraint 칸 index가 끊겼는지다(handle 없음은 거짓). 읽기 실패면 Warning 뒤 참(값을
    // 넣지 않게)이다.
    bool IsConstraintBroken(usize index) const noexcept;
    // constraint index의 선형 한계에 곱할 scale이다(scaleLinearLimits면 constraintScale_, 아니면 1
    // — PhysicsModule 9.9.11절).
    double LinearLimitScale(usize index) const noexcept;

    // constraintValues_[index]를 장면 constraint에 넣는다(선형 한계 × LinearLimitScale — handle이
    // 없거나 끊겼으면 무동작). 장면이 거부하면 Warning이다.
    void PushConstraintValues(usize index) noexcept;
    // constraintValues_[index]의 drive만 장면 constraint에 넣는다(handle이 없거나 끊겼으면
    // 무동작 — 9.9.4절). 장면이 거부하면 Warning이다.
    void PushConstraintDrives(usize index) noexcept;
    // skipCustom일 때 index constraint를 건너뛰는지다(자식 뼈 body가 있고 Default가 아님).
    bool SkipsCustomMotor(const PhysicsAssetShared& asset, usize index) const noexcept;
    // index constraint에 physics asset 프로필을 넣는다(UE ApplyConstraintProfile).
    void ApplyConstraintProfile(usize index, Name profile, bool defaultIfNotFound) noexcept;
    // 장면 constraint가 없는 constraint의 자식 뼈 아래 body를 켜고 drive를 끈다(UE
    // UpdateMeshForBrokenConstraints).
    void UpdateMeshForBrokenConstraints() noexcept;
    // 래그돌 constraint 끊김 통지다(PhysicsConstraintBrokenFn — constraintBroken을 낸다).
    static void OnRagdollConstraintBroken(World& world, ObjectHandle owner,
                                          PhysicsConstraintHandle constraint) noexcept;
    // 루트 body handle이 있으면 그 장면 자세를 읽는다(없거나 읽기 실패면 거짓).
    bool ReadRootBodyPose(BodyKinematics& out) const noexcept;
    // handle 있는 body마다 위치에 deltaLocation을 더하고 회전을 left × 회전 × right로 두어
    // TeleportPhysics로 옮긴 뒤 컴포넌트를 루트 body로 옮긴다(UE SetAllPhysicsPosition·Rotation·
    // ApplyDeltaToAllPhysicsTransforms의 공통 몫).
    void MoveAllBodies(const Vec3d& deltaLocation, const Quatd& left, const Quatd& right) noexcept;
    // 루트 body가 시뮬레이션 중이면 MeasureTransformToRoot를 부른다.
    void MeasureTransformToRootIfSimulating() noexcept;
    bool IsRootBodyAwake() const noexcept;
    // end physics 등록을 조건(9.5절 6)에 맞추고 천 항목 등록을 다시 판정한다(UE
    // UpdateEndPhysicsTickRegisteredState·UpdateClothTickRegisteredState 짝 — 13.3.3절).
    void UpdateEndPhysicsRegistration() noexcept;
    // end physics 콜백 등록만 조건에 맞춘다.
    void UpdateEndPhysicsCallback() noexcept;
    // 천 항목 등록을 맞춘다(UE UpdateClothTickRegisteredState — 13.3.3절·13.3.12절): 0·1번은
    // 주 Tick 켜짐 ∧ ShouldRunClothTick, 2번은 거기에 기다림 꺼짐까지. 시작 전(NotReady)이면 판정만
    // 하고 끝난다.
    void UpdateClothTickRegistration() noexcept;
    // 천 항목 function을 phase 단계로 wanted에 맞춰 등록·해제한다(설정은 주 Tick을 따른다).
    void SetClothTickFunctionRegistered(uint8 function, TickPhase phase, bool wanted) noexcept;
    // 천 항목 선행을 선언한다: 0번 → 주 Tick(UE SMC:807), 1번 → 0번, 2번 → 1번(이미 있으면
    // 그대로). 실패는 Warning이다.
    void RegisterClothTickPrerequisite() noexcept;
    // 1번 항목이 합류할지다(UE ShouldWaitForClothInTickFunction — waitForParallelClothTask ∨ CVar
    // physics.cloth.wait_for_task).
    bool ShouldWaitForClothInTickFunction() const noexcept;
    // 천 인스턴스를 만든다(RecreateClothingActors의 지우기 뒤 — 등록 hook 안에서도 부른다).
    Result<void> CreateClothingActors() noexcept;
    // 등록·메시 교체 자리의 다시 만들기다(실패는 Error — 13.3.5절 CXD31).
    void RecreateClothingActorsForLifetime() noexcept;
    // 천 인스턴스를 지운다(UE ReleaseAllClothingResources — 결과는 그대로 둔다).
    void ReleaseAllClothingResources() noexcept;
    // 인스턴스 문맥을 채운다(UE 인스턴스 FillContextAndPrepareTick — 13.3.6절 3–5).
    void FillClothContext(float delta, bool initialization) noexcept;
    // 진행 전 문맥 갱신이다(UE UpdateClothSimulationContext — 13.3.6절).
    void UpdateClothSimulationContext(float delta) noexcept;
    // 루트 본 이동·회전으로 teleport 모드를 고른다(UE CheckClothTeleport — 13.3.4절).
    void CheckClothTeleport() noexcept;
    // 다시 모으기 표지를 세우고 대기 teleport를 올린다(UE UpdateClothTransform — 13.4.1절).
    void UpdateClothTransform(TeleportMode teleport) noexcept;
    // 원천 항목의 알림 칸이 선 것이 있으면 모두 내리고 참이다(13.4.1절 소비 4).
    bool TakeClothCollisionSourceNotices() noexcept;
    // 외부 충돌을 다시 모은다(UE UpdateClothTransformImp — 13.4.5절).
    void UpdateClothTransformImp() noexcept;
    // 환경 충돌을 외부 목록 끝에 붙인다(UE ProcessClothCollisionWithEnvironment — 13.4.7절).
    void AppendClothEnvironmentCollisions() noexcept;
    // body가 자기 뼈 body면 그 physics asset 천 몫과 뼈 body 자세(WeldTargetWorldTransform)를
    // parts 끝에 더하고 참이다(13.4.9절 뼈 부분). 뼈 body가 아니거나 physics asset 사본·그 body가
    // 없으면 거짓이다. 오류: 할당 실패.
    Result<bool> AppendClothEnvironmentBonePart(PhysicsBodyHandle body,
                                                Array<ClothEnvironmentBody>& parts) const noexcept;
    // 원천 항목 entry를 source에서 외부 목록에 덧붙인다(UE FClothCollisionSource::
    // ExtractCollisions — 13.4.5절 2).
    void CopyClothCollisionSource(usize entry, const SkeletalMeshComponent& source) noexcept;
    // 원천 항목 entry를 지운다(원천이 살아 있으면 알림 구독을 뗀다 — 선행은 호출자가 뗀다).
    void EraseClothCollisionSource(usize entry) noexcept;
    // 원천 항목의 원천을 풀 수 있는지다(자기 자신은 늘 참 — UE SourceComponent.IsValid()).
    bool IsClothCollisionSourceAlive(ObjectHandle source) noexcept;
    // 천 시작 항목 → source 주 Tick 선행을 뗀다(Framework 출처 — 없으면 무시).
    void RemoveClothCollisionSourcePrerequisite(ObjectHandle source) noexcept;
    // pose 확정 알림을 낸다(13.4.2절).
    void BroadcastBoneTransformsFinalized() noexcept;
    // 결과를 clothData_에 되돌린다(UE WritebackClothingSimulationData — 13.3.8절).
    void WritebackClothingSimulationData() noexcept;
    // 천 시작 항목 본문이다(UE TickClothing·UpdateClothStateAndSimulate — 13.3.7절). 0번 항목은
    // end physics 등록 상태면 시작을 1번에 넘긴다(CXD14).
    void TickClothing(float delta) noexcept;
    // 1번 항목 본문이다(13.3.12절): 넘겨받은 시작, 그다음 기다림 합류.
    void TickClothPhysics(float delta) noexcept;
    // 13.3.7절 1–7이다(보임·막기 판정, 합류, 문맥 채우기, 시작).
    void RunClothTick(float delta) noexcept;
    // 준비한 진행을 worker·바로·제출 실패 갈래로 시작한다(13.3.12절 시작).
    void StartClothSimulation() noexcept;
    // 진행 중 작업과 합류하고 결과를 되돌린다(UE HandleExistingParallelClothSimulation —
    // 13.3.12절 합류).
    void JoinClothTask() noexcept;
    // 주 Tick 뒤 천 항목이 등록돼 있지 않은 프레임의 일이다(UE SMC:2051–2075 — 13.3.3절).
    void UpdateClothWhenNotTicking(float delta) noexcept;
    // kinematic 갱신을 물리 진행 전으로 미뤄도 되는지다(UE EAllowKinematicDeferral — 9.9.6절).
    enum class KinematicDeferral : uint8 {
        Allow,
        Disallow
    };
    // 지금 componentSpace_로 body를 옮긴다(UE UpdateKinematicBonesToAnim — 9.5절 5).
    // needsSkinning은 애니메이션 평가 뒤 호출인지다(per-poly 정점 갱신 — 9.9.1절 PH9e2c).
    // deferral이 Allow이고 미루는 조건이면 장면에 표시만 한다(9.9.6절).
    void UpdateKinematicBonesToAnim(TeleportMode teleport, bool needsSkinning,
                                    KinematicDeferral deferral = KinematicDeferral::Allow) noexcept;
    // per-poly body를 갱신한다(9.9.1절 PH9e2c — UE UpdateKinematicBonesToAnim의 per-poly 갈래):
    // needsSkinning이면 원천 정점을 지금 pose로 skinning해 형상 정점을 바꾸고, 그다음 body를
    // 컴포넌트 자리(생성 scale)로 옮긴다. deferral은 UpdateKinematicBonesToAnim과 같다.
    void UpdatePerPolyToAnim(TeleportMode teleport, bool needsSkinning,
                             KinematicDeferral deferral) noexcept;
    // 미루는 조건(deferKinematicBoneUpdate_ || 컴포넌트 충돌 켬 PhysicsOnly)이면 장면에 표시하고
    // 참이다(9.9.6절). 표시 실패는 Warning 뒤 거짓(바로 갱신)이다.
    bool DeferKinematicUpdate(TeleportMode teleport, bool needsSkinning) noexcept;
    // 뼈 body를 지금 pose·컴포넌트 transform으로 mode 이동한다. moveSimulating이 거짓이면
    // 시뮬레이션 body는 건너뛴다(바로 갱신·미룬 반영의 공통 몫).
    void PushBonesToBodies(TeleportMode mode, bool moveSimulating) noexcept;
    // 미룬 kinematic 갱신 반영이다(UE UpdateKinematicsOnDeferredSkelMeshes — 9.9.6절). per-poly는
    // 바로 갱신, 뼈 body는 (시뮬레이션 안 함 || teleport ≠ None)이면 늘 순간이동이다.
    void OnDeferredKinematicUpdate(TeleportMode teleport, bool needsSkinning) noexcept override;
    // per-poly 원천 정점을 지금 pose로 skinning해 perPolyVertices_에 쓴다(component 공간). 오류:
    // inverse bind·pose 길이가 메시 본 수와 다름(NotReady), 영향 뼈가 범위 밖(CorruptData),
    // 할당 실패.
    Result<void> SkinPerPolyVertices(const SkinnedMeshShared& mesh) noexcept;
    // 컴포넌트가 시뮬레이션하는 루트 body를 따라가는지다.
    bool FollowsRootBody() const noexcept;
    // 루트 body 자세로 컴포넌트를 옮긴다(UE SyncComponentToRBPhysics).
    void SyncComponentToRootBody() noexcept;
    // 지금 월드 위치·회전을 뼈 body 기준 자세로 적는다(11.3.3절 — body와 맞춘 곳이 부른다).
    void RecordBodyReferencePose() noexcept;
    // 물리 자세를 애니메이션 pose에 섞는다(UE PerformBlendPhysicsBones). 섞었으면 참이다.
    bool BlendPhysicsBones() noexcept;
    // 섞기 결과가 올라가 있으면 애니메이션 pose로 되돌린다(skinning·bounds·소켓 갱신).
    void RestoreAnimationPose() noexcept;
    // pose를 쓴 뒤 부른다: skinning을 표시하고, 마무리를 미루는 중이 아니면 bounds·소켓 자식을
    // 바로 갱신한다(미루는 중이면 end physics 마무리가 한다 — 소켓 자식 body가 step 동안 섞기 전
    // pose로 가지 않게).
    void OnPoseWritten() noexcept;
    // 미룬 마무리를 한다(UE FinalizeAnimationUpdate — skinning·소켓 자식·overlap·bounds·follower).
    void FinalizeDeferredPose() noexcept;
    // 애니메이션 시간을 진행할 수 있는 컴포넌트인지다(AnimationComposition 6.9절). leader의 pose를
    // 따르거나, 밖에서 받은 자세를 보이거나, 애니메이션을 껐으면 거짓이다.
    bool CanAnimate() const noexcept;
    // 이번 프레임의 시간 진행(이동이 이미 했으면 건너뛴다), Actor 이동, pose 평가, 이벤트를 차례로
    // 한다. pose를 계산하는 Tick이었는지 돌려준다.
    bool TickAnimation(const TickContext& context) noexcept;
    // 시간을 deltaSeconds(배율 적용 전)만큼 진행하고 즉시 이벤트를 부른다. 결과는
    // animationAdvance_에 남는다. pose와 그 밖의 이벤트는 그대로다(SkeletalMeshRootMotion.cpp).
    void AdvanceAnimation(double deltaSeconds) noexcept;
    // AdvanceAnimation이 남긴 이벤트와 통지를 낸다.
    void SendAnimationEvents() noexcept;
    // 방금 진행한 시간의 움직임이다. compositionsAdvanced는 컴포지션의 시간도 흘렀는지다. 없으면
    // 비어 있다.
    Optional<Transform3f> CollectRootMotion(bool compositionsAdvanced) noexcept;
    // 단일 클립이 방금 진행한 시간에 낸 움직임이다. 없으면 비어 있다.
    Optional<Transform3f> ClipRootMotion() const noexcept;
    // 자세의 속성이 낸 움직임으로 Actor를 옮기는지다. 재생 중인 컴포지션은 보지 않는다
    // (SkeletalMeshAttributeRootMotion.cpp).
    bool IsMovedByAttribute() const noexcept;
    // 주 재생이나 후처리를 deltaSeconds만큼 갱신했다.
    void AddAttributeMotionTime(double deltaSeconds) noexcept;
    // 방금 계산한 자세의 이동량을 모은다.
    void TakeAttributeMotion() noexcept;
    // deltaSeconds 동안의 움직임이다. 재생의 움직임을 쓸 차례면 비어 있다.
    // compositionMoves는 컴포지션이 이번 진행의 움직임을 정하는지다.
    Optional<Transform3f> AdvanceAttributeMotion(double deltaSeconds,
                                                 bool compositionMoves) noexcept;
    void StopAttributeMotion() noexcept;
    // 스스로 진행한 Tick의 움직임을 Actor에 쓰거나, 직접 움직이는 Actor를 위해 갖고 있는다.
    void ApplyOwnRootMotion(double deltaSeconds) noexcept;
    // 움직임을 Actor에 써도 되는지다. 떼였거나 파괴를 기다리면 거짓이다.
    bool CanApplyRootMotion() const noexcept;
    // Actor의 root 컴포넌트로 function을 부른다. root가 없으면 부르지 않는다.
    template <class Function>
    void WithOwnerRoot(Function&& function) noexcept;
    // root motion으로 옮겨도 되는 root인지다. 서버가 옮기거나, 옮길 수 없거나(한 번 Warning),
    // 물리가 움직이면 거짓이다.
    bool CanMoveOwnerRoot(const SceneComponent& root) noexcept;
    // Actor의 root를 motion만큼 옮긴다(UE에는 없다 — 8.3.3절).
    void MoveOwnerRoot(SceneComponent& root, const Transform3f& motion) noexcept;
    // 컴포지션 재생 상태를 처음 쓸 때 만든다. 오류: 할당 실패.
    Result<void> EnsureAnimationCompositions() noexcept;

    // --- Sparks가 부르는 컴포지션 함수(Docs/Design/AnimationComposition 6.11절) ---
    // 같은 이름의 C++ 함수를 부른다. 이름은 문자열로, 옵션은 풀어서 받는다. 빈 문자열은 빈
    // 이름이다. 오류는 C++ 함수와 같고, World에 없으면 Unsupported, 이름을 만들지 못하면 그 오류다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "PlayAnimationComposition")
    Result<AnimationCompositionHandle>
    ScriptPlayAnimationComposition(const SoftObjectRef<AnimationComposition>& composition,
                                   float playRate, StringView startSection) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "PlayAnimationCompositionFrom")
    Result<AnimationCompositionHandle>
    ScriptPlayAnimationCompositionFrom(const SoftObjectRef<AnimationComposition>& composition,
                                       float playRate, float startPosition, bool stopOthersInGroup,
                                       Optional<float> blendInTime) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "PlayClipInSlot")
    Result<AnimationCompositionHandle>
    ScriptPlayClipInSlot(const SoftObjectRef<AnimationClip>& clip, StringView slot,
                         float blendInTime, float blendOutTime, float playRate, float loopCount,
                         float blendOutTriggerTime, float startPosition) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "StopAnimationComposition")
    Result<void> ScriptStopAnimationComposition(AnimationCompositionHandle handle,
                                                Optional<float> blendOutTime) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "StopAnimationCompositionsInGroup")
    Result<void> ScriptStopAnimationCompositionsInGroup(StringView slotGroup,
                                                        Optional<float> blendOutTime) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "StopAllAnimationCompositions")
    Result<void> ScriptStopAllAnimationCompositions(Optional<float> blendOutTime) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "JumpToAnimationCompositionSection")
    Result<void> ScriptJumpToAnimationCompositionSection(AnimationCompositionHandle handle,
                                                         StringView section) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetNextAnimationCompositionSection")
    Result<void> ScriptSetNextAnimationCompositionSection(AnimationCompositionHandle handle,
                                                          StringView section,
                                                          StringView next) noexcept;
    // leaderMesh는 leader를 재생하는 메시다. null이면 StaleHandle이다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "FollowAnimationComposition")
    Result<void> ScriptFollowAnimationComposition(AnimationCompositionHandle handle,
                                                  WeakObjectRef<SkeletalMeshComponent> leaderMesh,
                                                  AnimationCompositionHandle leader) noexcept;
    // 끝난 재생이면 값이 없다. 섹션 이름을 할당하지 못하면 Warning을 내고 값이 없다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "FindAnimationComposition")
    Optional<AnimationCompositionScriptStatus>
    ScriptFindAnimationComposition(AnimationCompositionHandle handle) const noexcept;
    // 그룹에 활성인 재생이 없으면 값이 없다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ActiveAnimationComposition")
    Optional<AnimationCompositionHandle>
    ScriptActiveAnimationComposition(StringView slotGroup) const noexcept;

    // 연결된 스크립트 처리기가 있으면 스크립트용 이벤트를 낸다. 문자열을 할당하지 못하면 Warning을
    // 내고 내지 않는다. 처리기를 불러도 되는지는 부르는 쪽이 본다.
    void BroadcastScriptClipEvent(const SkeletalMeshClipEvent& event) noexcept;
    void BroadcastScriptCompositionChange(const AnimationCompositionChange& change) noexcept;
    void BroadcastScriptStateChange(const AnimationStateChange& change) noexcept;

    // --- Sparks가 부르는 애니메이션 그래프 함수(Docs/Design/AnimationGraph 20.2절) ---
    // 같은 이름의 C++ 함수를 부른다. 이름은 문자열로 받는다. 값을 넣는 함수의 오류는 C++ 함수와
    // 같고, World에 이름 pool이 없으면 Unsupported, 이름을 만들지 못하면 그 오류다. 읽는 함수는
    // 모르는 이름을 만들지 않는다. 그런 이름이면 비어 있다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetAnimationParameterBool")
    Result<void> ScriptSetAnimationParameterBool(StringView name, bool value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetAnimationParameterInt")
    Result<void> ScriptSetAnimationParameterInt(StringView name, int32 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetAnimationParameterFloat")
    Result<void> ScriptSetAnimationParameterFloat(StringView name, float value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetAnimationParameterVec2")
    Result<void> ScriptSetAnimationParameterVec2(StringView name, Vec2 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetAnimationParameterVec3")
    Result<void> ScriptSetAnimationParameterVec3(StringView name, Vec3 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetAnimationParameterName")
    Result<void> ScriptSetAnimationParameterName(StringView name, StringView value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationParameterBool")
    Optional<bool> ScriptAnimationParameterBool(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationParameterInt")
    Optional<int32> ScriptAnimationParameterInt(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationParameterFloat")
    Optional<float> ScriptAnimationParameterFloat(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationParameterVec2")
    Optional<Vec2> ScriptAnimationParameterVec2(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationParameterVec3")
    Optional<Vec3> ScriptAnimationParameterVec3(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationParameterName")
    Optional<String> ScriptAnimationParameterName(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetAnimationLayer")
    Result<void> ScriptSetAnimationLayer(StringView layer,
                                         const SoftObjectRef<AnimationGraph>& graph) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ResetAnimationLayer")
    Result<void> ScriptResetAnimationLayer(StringView layer) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "IsAnimationLayerLoadPending")
    bool ScriptIsAnimationLayerLoadPending(StringView layer) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "CurrentAnimationState")
    Optional<String> ScriptCurrentAnimationState(StringView machine) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationStateWeight")
    Optional<float> ScriptAnimationStateWeight(StringView machine, StringView state) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationStateSeconds")
    Optional<float> ScriptAnimationStateSeconds(StringView machine) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RequestAnimationTransition")
    Result<void> ScriptRequestAnimationTransition(StringView name, float lifetime) noexcept;
    // 빈 문자열이면 주 그래프의 요청 전부다. 모르는 이름이면 아무것도 하지 않는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ClearAnimationTransitionRequests")
    void ScriptClearAnimationTransitionRequests(StringView name) noexcept;

    // --- Sparks가 부르는 애니메이션 속성 함수(Docs/Design/AnimationRuntime 10.5절) ---
    // FindAnimationAttribute와 같고, 이름은 문자열로 받는다. 없거나 모르는 이름이면 비어 있다. 글을
    // 할당하지 못하면 Warning을 내고 비어 있다. 스크립트에서는 lookup을 늘 적는다.
    //
    //   let step = mesh.AnimationAttributeInt("hand_r", "Step", AnimationAttributeLookup.BoneOnly);
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationAttributeFloat")
    Optional<float> ScriptAnimationAttributeFloat(StringView bone, StringView attribute,
                                                  AnimationAttributeLookup lookup) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationAttributeInt")
    Optional<int32> ScriptAnimationAttributeInt(StringView bone, StringView attribute,
                                                AnimationAttributeLookup lookup) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationAttributeVector")
    Optional<Vec3> ScriptAnimationAttributeVector(StringView bone, StringView attribute,
                                                  AnimationAttributeLookup lookup) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationAttributeQuaternion")
    Optional<Quat>
    ScriptAnimationAttributeQuaternion(StringView bone, StringView attribute,
                                       AnimationAttributeLookup lookup) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationAttributeTransform")
    Optional<Transform3f>
    ScriptAnimationAttributeTransform(StringView bone, StringView attribute,
                                      AnimationAttributeLookup lookup) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AnimationAttributeText")
    Optional<String> ScriptAnimationAttributeText(StringView bone, StringView attribute,
                                                  AnimationAttributeLookup lookup) const noexcept;

    // 루트 body 번호를 찾는다(메시 뼈 순서로 처음 body가 있는 뼈).
    int32 FindRootBodyIndex(const PhysicsAssetShared& asset) const noexcept;
    // 래그돌 body·constraint·쌍을 만든다(실패하면 만든 것을 지운다).
    Result<void> CreateArticulated(PhysicsScene& scene, const PhysicsAssetShared& asset) noexcept;
    // 래그돌 body·constraint를 지우고 상태 배열을 비운다.
    void DestroyArticulated() noexcept;
    // per-poly 물리 상태를 만든다(9.9.1절 PH9e2b2): 원천이 있으면 PrimitiveComponent 경로의 body
    // 하나, 없으면 Warning PerPolyCollisionUnavailable(한 번) 뒤 body 없이 성공한다.
    Result<void> CreatePerPolyState() noexcept;
    // 상태 배열을 body·constraint 수에 맞춰 잡는다. 오류: 할당 실패.
    Result<void> ReserveArticulated(usize bodies, usize constraints) noexcept;

    // 클립 로드 통지 함수다(33.4절 — 에셋 범위에서 공유 사본, World 범위에서 넣기).
    static void OnClipReady(const ComponentAssetReady& ready) noexcept;
    // 등록된 동안 모드에 맞는 재생만 있게 한다. 앞 모드의 것을 먼저 끝낸다. 상태를 바꾼 뒤 부르면
    // 되고, 이벤트 처리기가 그 사이 또 바꿨으면 마지막 상태에 맞춘다.
    void RefreshMainPlayback() noexcept;
    // 단일 재생과 그래프가 모두 없는 pose를 보인다. 남은 컴포지션과 관성 블렌드는 참조 pose 위에
    // 이어진다.
    void ShowRemainingPose() noexcept;
    // 받은 pose가 있는지다(SkeletalMeshGivenPose.cpp).
    bool HasGivenPose() const noexcept;
    // 지금 재생하는 방식이다. animationMode가 그것이어도 다른 컴포넌트가 pose를 주면 거짓이다.
    bool PlaysAsGraph() const noexcept;
    bool PlaysAsSingleNode() const noexcept;

    // --- 애니메이션 그래프(SkeletalMeshAnimationGraph.cpp) ---
    Result<void> EnsureGraphPlayback() noexcept;
    Result<void> SetParameterValue(const AnimationGraphParameterValue& value) noexcept;
    Optional<AnimationGraphValue> FindParameterValue(Name name,
                                                     AnimationValueType type) const noexcept;
    // 로드 자리를 쥐고, 조건이 맞으면 시작한다. 이미 쥐었으면 시작만 본다.
    void OpenAnimationGraph() noexcept;
    // animationGraph가 바뀌었다. 앞 그래프에 준 값과 레이어, 요청을 버리고 앞 그래프를 닫는다. 지금
    // 보이는 pose와 관성은 남아 새 그래프의 첫 pose가 이어받는다.
    void DropAnimationGraph() noexcept;
    // 그래프를 비웠으면 남은 것으로 pose를 다시 만든다.
    void ShowPoseWithoutGraph() noexcept;
    // 재생을 멈추고 자료와 로드 자리를 놓는다. pose는 그대로 둔다. broadcastEnded면 진행 중인 구간
    // 이벤트의 끝을 낸다.
    void CloseAnimationGraph(bool broadcastEnded) noexcept;
    // 로드 자리를 쥐었고 enableAnimation이 켜져 있고 자료와 메시가 있으면 인스턴스를 만들어 시간
    // 0으로 갱신한다. 이미 재생 중이거나 이 메시와 자료로 실패한 적이 있으면 무동작이다.
    void StartAnimationGraph() noexcept;
    // 그래프를 로드하는 중이거나, 자료가 있고 아직 시작하지 않았는지다. 시작에 실패했으면 거짓이다.
    bool WaitsForAnimationGraph() const noexcept;
    // 메시가 바뀌어 인스턴스를 지운 그래프의 구간 이벤트를 끝낸다.
    void EndStoppedGraphEvents() noexcept;
    // deltaSeconds에 globalAnimRateScale을 곱한 만큼 갱신한다. isStarting이면 root motion을
    // 뽑지 않는다. 오류: 할당 실패.
    Result<void> UpdateAnimationGraph(double deltaSeconds, bool isStarting) noexcept;
    // 마지막 갱신에서 상태가 바뀐 것을 내고, sendsClipEvents면 이벤트를 낸다.
    void SendAnimationGraphEvents(bool sendsClipEvents) noexcept;
    // playback의 것을 channel로 낸다. 주 그래프와 후처리 그래프가 같이 쓴다.
    void SendGraphEvents(SkeletalMeshGraphPlayback& playback, SkeletalMeshClipEventChannel& channel,
                         bool sendsClipEvents) noexcept;
    void BroadcastStateChanges(Span<const AnimationStateChange> changes) noexcept;
    // 그래프의 pose를 local의 required 평가 목록 칸에 쓴다. isQuery면 관성을 뺀 자세이고 다음
    // 평가를 바꾸지 않는다. 오류: AnimationGraphInstance::Evaluate와 같다.
    Result<void> EvaluateAnimationGraph(const SkinnedMeshShared& mesh,
                                        const RequiredBones& required, bool isQuery,
                                        Span<Transform3f> local, PoseChannels& channels) noexcept;
    // 그래프가 inputs의 이번 프레임 상태를 읽으므로 그 Tick 뒤에 돌게 한다. 앞서 기다리던 것 가운데
    // inputs에 없는 것은 놓는다. 이미 돌고 있는 이번 Tick의 순서는 바뀌지 않는다.
    void WaitForAnimationInputs(const AnimationTickPrerequisites& inputs) noexcept;
    // 지금 재생하는 그래프나 후처리 그래프가 컴포넌트의 값을 읽는지다.
    bool ReadsAnimationInputs() const noexcept;
    // 지금 재생하는 그래프나 후처리 그래프가 커브에 따라 자세를 바꾸는지다.
    bool PoseReadsCurves() const noexcept;
    // leader가 이번 LOD에서 계산한 leaderBones를 받아 값이 있는 이 메시의 본이다(오름차순). 다음에
    // 부를 때까지 유효하다.
    Span<const uint16> FollowedBones(Span<const uint16> leaderBones) const noexcept;
    // 그래프의 평가에 주는 이 컴포넌트의 설정과 위치다. 돌려준 것이 collision을 가리키므로, 부르는
    // 쪽이 평가가 끝날 때까지 갖고 있는다.
    AnimationGraphEvaluation MakeGraphEvaluation(const SkinnedMeshShared& mesh,
                                                 const RequiredBones& required,
                                                 const CollisionQuery& collision,
                                                 bool isQuery) noexcept;
    // Everything일 때 그래프와 그 슬롯에 보이는 컴포지션의 움직임을 합친 것이다.
    Optional<Transform3f> CollectGraphRootMotion(bool compositionsAdvanced) noexcept;
    static void OnGraphReady(const ComponentAssetReady& ready) noexcept;
    // 새 그래프를 로드하지 못했다. 미룬 슬롯 확인을 한다.
    void OnAnimationGraphLoadFailed() noexcept;
    void RequestGraphLoad() noexcept;
    void ReleaseGraphLoad() noexcept;
    // asset을 slot으로 부탁한다. 부탁하지 못하면 Warning을 낸다.
    void RequestGraphAsset(AssetId asset, uint32 slot) noexcept;
    // 이름의 글자를 읽을 pool이다. 메시와 World에 모두 없으면 nullptr이다.
    NamePool* AnimationNames() const noexcept;

    // --- 후처리 그래프(SkeletalMeshPostProcess.cpp) ---
    // 이 컴포넌트가 쓸 그래프다. 쓸 것이 없으면 null id이고, 메시를 로드하지 않아 아직 모르면 비어
    // 있다.
    Optional<AssetId> ChosenPostProcessGraph() const noexcept;
    // 등록만 하면 후처리가 돌 수 있는지다: 켜져 있고, 다른 pose를 따르지 않고, 그래프가 주 그래프와
    // 다르다. 쓸 그래프를 아직 모르면 참이다.
    bool AllowsPostProcess() const noexcept;
    bool AllowsPostProcessLod() const noexcept;
    // 지금 pose를 고치는지다. 성공한 갱신이 없거나 마지막 갱신이 실패했으면 거짓이다.
    bool RunsPostProcess() const noexcept;
    Result<void> EnsurePostProcess() noexcept;
    // 게임이 준 값을 적을 곳이다. 오류: 쓸 후처리 그래프가 없음 NotReady, 할당 실패.
    Result<void> OpenPostProcessValues() noexcept;
    // 쓸 그래프가 바뀌었으면 앞의 그래프에 준 값을 버린다.
    void SyncPostProcessValues() noexcept;
    void ForgetPostProcessValues() noexcept;
    // 지금 상태에 맞게 앞의 그래프를 닫고 새 그래프를 로드하거나 시작한다. 상태를 바꾼 뒤 부르면
    // 되고, 이벤트 처리기가 그 사이 또 바꿨으면 마지막 상태에 맞춘다. isRegistering은 OnRegister
    // 안인지다.
    void RefreshPostProcess(bool isRegistering = false) noexcept;
    // 재생을 멈추고 자료와 로드 자리를 놓는다. 준 값과 고른 레이어는 남는다.
    void ClosePostProcess(bool broadcastEnded) noexcept;
    bool CanStartPostProcess() const noexcept;
    // 조건이 맞으면 인스턴스를 만들어 시간 0으로 갱신한다.
    void StartPostProcess() noexcept;
    // 메시가 바뀌었다. 인스턴스를 지운다.
    void StopPostProcess() noexcept;
    void EndStoppedPostProcessEvents() noexcept;
    // 쓸 후처리 그래프가 없는데 시작 값에 후처리의 것이 있으면 Warning을 낸다.
    void ReportUnusedPostProcessParameters() const noexcept;
    // 갱신했으면 참이다.
    bool AdvancePostProcess(double deltaSeconds) noexcept;
    Result<void> UpdatePostProcess(double deltaSeconds, bool isStarting) noexcept;
    // 새로 계산한 clipLocal_과 clipChannels_를 고친다. 실패하면 Warning을 내고 그대로 둔다.
    void ApplyPostProcess(const SkinnedMeshShared& mesh) noexcept;
    // 물어보기만 하는 local을 고친다. 오류: AnimationGraphInstance::Evaluate와 같다.
    Result<void> QueryPostProcess(const SkinnedMeshShared& mesh, const RequiredBones& required,
                                  Span<Transform3f> local, PoseChannels& channels) noexcept;
    // endsActive면 진행 중인 구간만 끝낸다.
    void SendPostProcessEvents(bool sendsClipEvents, bool endsActive) noexcept;
    // path가 후처리 그래프의 것인지다.
    bool IsPostProcessPath(Name path) const noexcept;
    // 단일 재생의 제목이다(SkeletalMeshAnimationText.cpp).
    void DescribeSingleAnimation(SkeletalMeshAnimationText& text,
                                 StringBuilderBase& out) const noexcept;
    // 따르는 컴포넌트의 경로다. 오류: 할당 실패.
    Result<void> DescribeLeader(SkeletalMeshAnimationText& text, ObjectHandle leader,
                                StringBuilderBase& out) const noexcept;
    // pose를 주는 컴포넌트의 경로다. 오류: 할당 실패.
    Result<void> DescribePoseSource(SkeletalMeshAnimationText& text,
                                    StringBuilderBase& out) const noexcept;
    // title 뒤에 component의 경로를 붙이고 제목 줄을 끝낸다. 오류: 할당 실패.
    Result<void> DescribeOther(SkeletalMeshAnimationText& text, StringView title,
                               ObjectHandle component, StringBuilderBase& out) const noexcept;
    // 후처리를 쓰면 제목과 켠 부분을 쓴다. 오류: DescribeAnimation과 같다.
    Result<void> DescribePostProcess(SkeletalMeshAnimationText& text,
                                     const SkeletalMeshAnimationDescription& parts) const noexcept;
    // role의 재생이다. 돌고 있지 않으면 nullptr이다.
    const SkeletalMeshGraphPlayback* FindRunning(SkeletalMeshGraphRole role) const noexcept;
    void VisitAnimationDebugViews(SkeletalMeshGraphRole role,
                                  const AnimationDebugVisitor& visitor) const noexcept;
    // path의 상태 기계나 레이어가 있을 재생이다. 없으면 nullptr이다.
    SkeletalMeshGraphPlayback* FindPlayback(Name path) const noexcept;
    // 위와 같지만 재생 중일 때만 준다.
    const SkeletalMeshGraphPlayback* FindPlaying(Name path) const noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // path의 재생이 지금 돌 때만 준다. LOD 때문에 쉬는 후처리는 돌지 않는 것이다.
    SkeletalMeshGraphPlayback* FindDebugged(Name path) const noexcept;
#endif

    // --- 애니메이션 레이어(SkeletalMeshAnimationLayerApi.cpp) ---
    Result<void> ChooseAnimationLayers(Span<const AnimationLayerChoice> choices) noexcept;
    bool HasPendingAnimationLayers() const noexcept;
    // 쓰지 않게 된 로드 자리를 놓고, 새로 고른 것을 부탁한다. 그래프의 로드 자리를 쥐고 있지 않으면
    // 부탁하지 않는다.
    void RefreshAnimationLayerLoads() noexcept;
    void RefreshPostProcessLayerLoads() noexcept;
    // playback의 레이어를 firstSlot부터의 자리로 로드한다. holdsLoads가 거짓이면 놓기만 한다.
    void RefreshLayerLoads(SkeletalMeshGraphPlayback& playback, uint32 firstSlot,
                           bool holdsLoads) noexcept;
    // 로드가 끝난 레이어를 넣는다. 레이어를 기다리던 그래프면 시작한다.
    void PlaceAnimationLayers() noexcept;
    void PlacePostProcessLayers() noexcept;
    // 바꾼 레이어를 끼운 갱신이 성공했다.
    void OnAnimationLayersPlaced() noexcept;
    static void OnAnimationLayerReady(const ComponentAssetReady& ready) noexcept;

    // 시작 조건(enableAnimation·AnimationSingleNode)이다.
    bool WantsSingleNode() const noexcept;
    // 등록된 동안 조건에 맞게 단일 노드를 시작·끝낸다(enableAnimation 끄기는 끝내지 않는다).
    void RefreshSingleNode() noexcept;
    // 필드 Apply다(38.15절). 재생·천·물리를 부르는 일은 편집 효과로 미룬다.
    void OnAnimationFieldAssigned() noexcept;
    void OnStartValueAssigned() noexcept;
    void OnInitialPositionAssigned() noexcept;
    void OnAnimationGraphAssigned() noexcept;
    void OnGraphStartValueAssigned() noexcept;
    void OnPostProcessFieldAssigned() noexcept;
    void OnSlotLayersAssigned() noexcept;
    void OnAttributeRootMotionAssigned() noexcept;
    void OnClothFieldAssigned() noexcept;
    // 편집한 시작 값으로 돌고 있는 재생을 다시 시작한다.
    void ApplyEditedStartValues() noexcept;
    // 위에서 단일 노드의 몫과, 주 그래프와 후처리 그래프의 몫이다.
    void ApplyEditedSingleNodeValues() noexcept;
    void ApplyEditedGraphStartValues() noexcept;
    // 단일 노드를 끝내고 저장 값으로 다시 시작한다. Ended 처리기가 모드를 바꿨으면 끝난 채로 둔다.
    void RestartSingleNode() noexcept;

    // 저장 값만 쓴다. 효과를 쥐고 쓰므로 Apply가 다시 맞출 표지를 세우지 않는다.
    template <typename Param, typename Value>
    void StoreOnly(Result<void> (SkeletalMeshComponent::*assign)(Param) noexcept,
                   const Value& value) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, assign, value);
    }

    // 위와 같고, 실패를 돌려준다. 값을 쓴 뒤의 통지 오류일 수도 있다.
    template <typename Param, typename Value>
    Result<void> TryStoreOnly(Result<void> (SkeletalMeshComponent::*assign)(Param) noexcept,
                              const Value& value) noexcept {
        HoldEditEffect(EditEffect::Rebuild);
        auto assigned = (this->*assign)(value);
        ReleaseEditEffect(EditEffect::Rebuild);
        return assigned;
    }

    // currentClip = animationToPlay로 잡고 클립을 요청한다.
    void StartSingleNode() noexcept;
    // 클립 요청·사본·binding을 놓고 currentClip을 비운다.
    // broadcastEnded면 활성 구간 이벤트의 Ended를 낸다(해제는 내지 않는다). keepsCompositions면
    // 진행 중인 컴포지션을 참조 pose 위에 바로 다시 평가한다. 아니면 참조 pose만 남긴다.
    void StopSingleNode(bool broadcastEnded, bool keepsCompositions = true) noexcept;
    void RequestClipLoad() noexcept;
    void ReleaseClipLoad() noexcept;
    // requested의 사본(주소 data)을 넣기 전에 앞 사본의 이벤트를 끝낸다. 처리기가 클립을 바꿔 이
    // 사본이 낡았으면 거짓이다. 오류: 지금 클립의 사본이 아니면 InvalidArgument.
    Result<bool> BeginLoadedAnimation(AssetId requested, const void* data) noexcept;
    // 클립과 블렌드의 사본, binding을 놓는다.
    void ReleaseLoadedAnimation() noexcept;
    // 지금 재생 자료다. 그래프의 자료를 쥐고 있으면 그것이다. 로드 전이면 비어 있다.
    SkeletalMeshAnimationSource AnimationSource() const noexcept;
    // 메시·애니메이션 사본으로 binding을 다시 만든다(실패는 Warning 뒤 binding 없음).
    void RebuildClipBinding() noexcept;
    bool BindLoadedClip(const SkinnedMeshShared& mesh) noexcept;
    bool BindLoadedBlend(const SkinnedMeshShared& mesh) noexcept;
    // skeleton이 메시의 스켈레톤인지다. 아니면 Warning을 낸다.
    bool MatchesMeshSkeleton(const SkinnedMeshShared& mesh, AssetId skeleton) const noexcept;
    // 블렌드를 재생하면 지금 입력과 위치에서 처음부터 다시 시작한다.
    void RestartBlend() noexcept;
    // 단일 재생을 처음부터 할 때 바퀴 수와 미리 보기 바탕의 시간을 되돌린다.
    void ResetBlendClock() noexcept;
    // 단일 노드 API를 쓸 수 있는지다(아니면 Warning — api는 로그 이름).
    bool CanUseSingleNodeApi(const char* api) const noexcept;
    // 위치를 AnimationLength로 자른다(사본이 없으면 그대로).
    void ClampClipTime() noexcept;
    // 단일 재생의 시간을 deltaSeconds(globalAnimRateScale을 곱한 값)만큼 진행한다(UE
    // AdvanceTime·끝 정지). 클립이 지나간 구간을 돌려준다. 블렌드면 표본의 구간이
    // SkeletalMeshBlendPlayback에 남고 결과는 뜻이 없다. 재생 자료가 있을 때만 부른다.
    ClipTravel AdvanceSingleNode(double deltaSeconds) noexcept;
    // 지나간 구간의 이벤트를 queue·tracker를 거쳐 바로 낸다(pose Tick·SetPosition). 클립은
    // travel을, 블렌드는 samples를 쓴다. 발행 중(처리기 안)이면 구간을 모아 두고 바깥 발행이 끝난
    // 뒤 이어 낸다.
    void DispatchClipEvents(const ClipTravel& travel,
                            Span<const AnimationBlendSamplePlayback> samples) noexcept;
    // 모아 둔 구간의 이벤트다.
    bool HasClipEventHits() const noexcept;
    void ClearClipEventHits() noexcept;
    // 모은 구간으로 발행 차례를 돌고, 처리기가 요청한 끝(EndClipEvents)을 맨 뒤에 낸다.
    void RunClipEventRounds(const SkeletalMeshAnimationSource& source) noexcept;
    // channel의 queue로 활성 구간을 고치고 이번 프레임의 목록을 낸다(발행 중 표지 안에서). 할당에
    // 실패하면 Warning을 내고 거짓이다.
    bool BroadcastQueuedEvents(const SkeletalMeshAnimationSource& source,
                               SkeletalMeshClipEventChannel& channel) noexcept;
    // 활성 구간을 EndAll로 끝내고 Ended를 낸다(발행 중 표지 안에서).
    void EndActiveClipEvents(const SkeletalMeshAnimationSource& source,
                             SkeletalMeshClipEventChannel& channel) noexcept;
    // 활성 구간 이벤트를 끝낸다(broadcast면 Ended를 낸다, 아니면 비우기만). 발행 중이면 바깥
    // 발행이 끝난 뒤로 미룬다(UE는 처리기 안 클립 교체를 다음 TriggerAnimNotifies에서 끝낸다).
    void EndClipEvents(bool broadcast) noexcept;
    // 위와 같다. source는 channel의 활성 구간을 낸 재생 자료다. 이미 놓은 자료의 끝을 낼 때 쓴다.
    void EndClipEvents(const SkeletalMeshAnimationSource& source,
                       SkeletalMeshClipEventChannel& channel, bool broadcast) noexcept;
    // events를 phase로 clipEvent에 낸다(파괴 대기면 Ended만 낸다 — 정리 기회).
    void BroadcastClipEvents(ClipEventPhase phase, Span<const DispatchedClipEvent> events,
                             const SkeletalMeshAnimationSource& source) noexcept;
    // 지금 시간의 pose와 커브와 속성을 clipLocal_과 clipChannels_에 계산한다. 애니메이션 그래프를
    // 재생하면 그 결과이고, 아니면 단일 클립(없으면 참조 pose) 위에 컴포지션을 덮는다. 보일 pose를
    // 새로 계산했으면 참이다. 재생하는 것이 없으면 참조 pose로 돌아가고 거짓이다.
    bool ComputeAnimationPose() noexcept;
    // 계산한 pose를 component 공간에 쓴다. 보간하는 중이면 보이는 pose를 쓴다.
    void ShowAnimationPose() noexcept;
    // Tick 밖에서 pose를 계산해 바로 보인다. 다음 Tick도 보간하지 않고 바로 계산한다.
    void EvaluateAnimationPose() noexcept;

    // 이번 Tick의 step을 정한다. SetPoseUpdateStep의 값이 있으면 그것이고, 없으면 화면 크기로
    // 정한다.
    void BeginPoseStep(double deltaSeconds) noexcept;
    // 화면 크기로 정하는 간격을 쓰는지다(Docs/Design/AnimationBudget 6장).
    bool UsesPoseUpdateRate() const noexcept;
    // 화면 크기로 정한 이번 Tick의 step이다.
    PoseUpdateStep AdvancePoseUpdateRate(double deltaSeconds) noexcept;
    // 메시의 Actor나 그 Instigator를 플레이어가 조종하는지다.
    bool IsOwnedByPlayer() noexcept;
    // 간격을 메시의 자리에 그린다.
    void DrawPoseUpdateRate() noexcept;
    // 이번 Tick의 pose를 계산하거나 보간한다. wantsPose는 보이는지에 따라 정한 값이다(8.4절).
    // pose를 새로 썼거나, 계산할 재생이 없어 바깥이 쓰는 pose를 그대로 쓰면 참이다.
    bool UpdatePose(bool wantsPose) noexcept;
    // step과 상관없이 바로 계산해야 하는지다.
    bool NeedsFreshPose() const noexcept;
    // 새로 계산하기 전에 지금 보이는 pose를 기억한다. 이을 pose가 없거나 할당에 실패하면 거짓이다.
    bool KeepShownPose() noexcept;
    // 계산한 pose를 바로 보인다.
    void CatchUpShownPose() noexcept;
    // 보이는 pose를 계산한 pose 쪽으로 이번 step만큼 옮긴다. 계약: KeepShownPose가 참이었다.
    void BlendShownPose() noexcept;
    // 계산하지 않은 Tick의 보간이다. 옮길 것이 없으면 거짓이다.
    bool MoveShownPose() noexcept;
    // 보간을 시작하는 Tick에 물리 body를 방금 계산한 pose로 옮긴다
    // (skipKinematicUpdateWhenInterpolating). clipLocal_을 계산한 바로 뒤에 부른다.
    void PoseBodiesAsComputed() noexcept;
    // component 공간의 pose로 kinematic body와 motor 목표를 옮긴다.
    void MoveBodiesToPose() noexcept;
    // 보이는 pose가 마지막으로 계산한 pose보다 뒤처져 있는지다.
    bool ShowsEarlierPose() const noexcept;
    // 화면에 보이는 local pose와, 함께 나르는 커브와 속성이다.
    Span<Transform3f> ShownLocalPose() noexcept;
    Span<const Transform3f> ShownLocalPose() const noexcept;
    const PoseChannels& ShownChannels() const noexcept;
    void WarnPoseNotInterpolated(ErrorCode error) const noexcept;
    // 편집 미리 보기가 옮긴 본이 있거나, 방금 모두 빼서 자세를 한 번 더 계산해야 하는지다.
    bool HasPreviewPose() const noexcept {
#if ROCKS_WITH_EDITOR_DATA
        return static_cast<bool>(previewPose_);
#else
        return false;
#endif
    }

    // morph와 PoseView가 보는 커브다. 편집기가 덮었으면 덮은 것이다.
    const CurveSet& ShownCurves() const noexcept;

    // ShownLocalPose로 component 공간을 채운다. 편집 미리 보기가 옮긴 본을 더한다.
    void FillAnimationPose(const SkinnedMeshShared& mesh, Span<Transform3f> component) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 지금 커브에 편집기의 값을 다시 덮는다. 덮은 것이 없으면 할 일이 없다.
    void ShowDebugCurves() noexcept;

    // 목록이 없으면 만든다. 오류: 할당 실패.
    Result<void> MakePreviewPose() noexcept;
    // 목록이 바뀐 뒤 자세를 다시 계산한다. 시간을 진행하는 중이면 그 뒤의 평가에 맡긴다.
    void RefreshPreviewPose() noexcept;

    // 바탕의 클립을 요청한다. 요청하지 못하면 실패로 친다. 등록하는 중이거나 등록한 뒤에 부른다.
    void RequestPreviewBaseLoad() noexcept;
    void ReleasePreviewBaseLoad() noexcept;
    // 바탕을 로드하지 못했다. 참조 pose로 돌아간다.
    void FailPreviewBaseLoad() noexcept;
    // 바탕을 지금 메시의 본과 연결한다. 쓸 수 없는 클립이면 Warning을 낸다.
    void BindPreviewBase() noexcept;
    // 가산 블렌드를 바탕에 더할 수 있는지다.
    bool ShowsPreviewBase() const noexcept;
    // 바탕이 바뀐 뒤 가산 블렌드의 자세를 다시 계산한다.
    void RefreshPreviewBasePose() noexcept;
#endif

    // 단일 클립(없으면 참조 pose) 위에 컴포지션을 덮은 local pose를 required의 평가 목록 칸에 쓴다.
    // component는 작업 버퍼로 쓴다. channels에는 컴포지션까지 합친 커브와 속성을 쓴다.
    // usesBaseCurves가 거짓이면 단일 클립의 커브는 넣지 않는다. 오류: 할당 실패. 그래도 pose는
    // 정해져 있다 (AnimationComposition 7.2절).
    Result<void> EvaluateLocalPose(const SkinnedMeshShared& mesh, const RequiredBones& required,
                                   Span<Transform3f> local, Span<Transform3f> component,
                                   PoseChannels& channels, bool usesBaseCurves) noexcept;
    // 단일 클립의 local pose를 required의 평가 목록 칸에 쓴다. 클립이 없으면 참조 pose다.
    // component는 작업 버퍼로 쓴다.
    void EvaluateBasePose(const SkinnedMeshShared& mesh, const RequiredBones& required,
                          Span<Transform3f> local, Span<Transform3f> component) const noexcept;
    // 단일 클립의 커브를 curves에 쓴다. 클립이 없으면 비운다.
    void EvaluateBaseCurves(CurveSet& curves) noexcept;
    // 단일 클립의 애니메이션 속성을 attributes에 쓴다. 커브의 평가를 꺼도 쓴다. 클립이 없으면
    // 비운다.
    void EvaluateBaseAttributes(const RequiredBones& required,
                                AnimationAttributeSet& attributes) noexcept;
    // 프로젝트 설정의 속성을 섞는 방식이다(AnimationAttributeSettings). 설정이 바뀌었으면 다시
    // 읽는다. nullptr이면 모두 Blend다. 다음에 부를 때까지 유효하다.
    const AnimationAttributeBlendModeTable* AttributeModes() noexcept;
    // 예측 LOD의 필요 본과 local pose 버퍼를 맞춘다. 오류: 할당 실패.
    Result<void> EnsureClipRequiredBones() noexcept;
    // 필요 본을 만들 LOD와, 만들어 둔 것이 지금 LOD, 보이기 상태, follower에 맞는지다.
    int32 ClipRequiredLod() const noexcept;
    bool HasCurrentRequiredBones() const noexcept;
    // LOD가 뺐어도 계산할 본을 clipExtraBones_에 모은다: physics asset body, 그리는 LOD의 천
    // 충돌체, follower(Docs/Design/MeshAnimationAssets 6.8.6절). 오류: 할당 실패.
    Result<void> CollectClipExtraBones() noexcept;
    // 평가하는 LOD(lod)보다 자세한 LOD를 그리면 그 LOD의 skinning 본을 clipComponentBones_에
    // 모은다. follower가 그리는 본도 넣는다. 오류: 할당 실패.
    Result<void> CollectClipComponentBones(int32 lod) noexcept;
    // 참조 pose로 되돌린다(애니메이션 pose를 썼을 때만).
    void RestoreReferencePose() noexcept;
    // 참조 pose가 아닌 pose를 계산할 까닭이 있는지다: 단일 클립, 그래프, 컴포지션, 남은 관성
    // 블렌드, 후처리 그래프.
    bool NeedsPoseEvaluation() const noexcept;

    // 컴포넌트의 관성 블렌드다(SkeletalMeshInertialPose.cpp — AnimationGraph 15.8절). 처음 쓸 때
    // 만들고, 만든 뒤로는 평가할 때마다 pose를 기억한다. 오류: 할당 실패.
    Result<void> EnsureInertialPose() noexcept;
    // 다음 평가에서 시작할 관성 블렌드를 넣는다. 실패는 Warning이고 섞지 않고 바뀐다.
    void RequestInertialBlend(const AnimationInertialRequest& request) noexcept;
    // 컴포지션이 부탁한 것을 넣고 비운다.
    void TakeCompositionInertialRequests() noexcept;
    // pose를 새로 계산하기 전에, 기억한 것이 없으면 지금 보이는 pose를 넣는다.
    void SeedInertialPose(const SkinnedMeshShared& mesh, Span<const Transform3f> local,
                          const CurveSet& curves) noexcept;
    // 새로 계산한 clipLocal_과 clipChannels_에 적용한다.
    void ApplyInertialPose(const SkinnedMeshShared& mesh) noexcept;
    // 보이던 pose가 애니메이션의 것이 아니게 됐을 때 모두 버린다(메시 교체, 참조 pose).
    void ForgetInertialPose() noexcept;
    // 기억한 pose와 진행 중인 것만 버린다(leader pose). 기다리던 요청은 다음 평가에서 시작한다.
    void ForgetInertialPoseHistory() noexcept;
    // 컴포지션이 부탁한 관성 블렌드가 컴포넌트나 그래프의 노드에 남아 있는지다.
    bool HasCompositionInertia() const noexcept;

    // 가중치를 0으로 하고 커브와 override를 차례로 쓴다.
    void WriteMorphWeights(Span<float> weights) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // DebugShowPose가 받은 가중을 같은 이름의 target에 쓴다. 계약: 보이는 중이고 weights는 모두 0,
    // 길이는 targets와 같다.
    void WriteDebugMorphs(const SkinnedMeshShared& mesh, Span<const SkinnedMorphTarget> targets,
                          Span<float> weights) const noexcept;
#endif
    // names·values override를 weights(targets 순)에 쓴다. maxWeight는 처음 쓸 때 읽는다.
    static void ApplyMorphOverrides(Span<const Name> names, Span<const float> values,
                                    Span<const SkinnedMorphTarget> targets, Span<float> weights,
                                    float& maxWeight, bool& hasMaxWeight) noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAnimationFieldAssigned", Name = "animationMode",
                   Edit, Category = "Animation", EnableIf = "enableAnimation")
    rocks::AnimationMode animationMode_ = rocks::AnimationMode::AnimationGraph;
    ROCKS_SETTER(AssignAnimationMode, animationMode_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAnimationGraphAssigned", Name = "animationGraph",
                   Edit, Category = "Animation", EnableIf = "enableAnimation",
                   Help = "Animation graph played when the animation mode is Animation Graph.")
    SoftObjectRef<AnimationGraph> animationGraph_;
    ROCKS_SETTER(AssignAnimationGraph, animationGraph_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnGraphStartValueAssigned",
                   Name = "initialParameters", Edit, Category = "Animation",
                   EnableIf = "enableAnimation",
                   Help = "Parameter values the animation graph starts with. Parameters that are "
                          "not listed start with the default declared by the graph. Names that "
                          "start with PostProcess/ belong to the post process graph.")
    Array<AnimationGraphParameterValue> initialParameters_;
    ROCKS_SETTER(AssignInitialParameters, initialParameters_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnGraphStartValueAssigned",
                   Name = "animationRandomSeed", Edit, Advanced, Category = "Animation",
                   EnableIf = "enableAnimation",
                   Help = "Seed for random players in the animation graph. 0 gives every component "
                          "its own seed.")
    uint32 animationRandomSeed_ = 0;
    ROCKS_SETTER(AssignAnimationRandomSeed, animationRandomSeed_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "OnPostProcessFieldAssigned", Name = "postProcessGraph", Edit,
        Category = "Animation", EnableIf = "enableAnimation",
        Help = "Animation graph that adjusts the final pose. When it is empty, the graph "
               "set on the mesh is used.")
    SoftObjectRef<AnimationGraph> postProcessGraph_;
    ROCKS_SETTER(AssignPostProcessGraph, postProcessGraph_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPostProcessFieldAssigned",
                   Name = "postProcessEnabled", Edit, Category = "Animation",
                   EnableIf = "enableAnimation",
                   Help = "Runs the post process graph of this component or its mesh.")
    bool postProcessEnabled_ = true;
    ROCKS_SETTER(AssignPostProcessEnabled, postProcessEnabled_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "postProcessMaxLod", Edit, Advanced, Category = "Animation",
                   EnableIf = "enableAnimation", DisplayName = "Post Process Maximum LOD", Min = -1,
                   Help = "Last LOD at which the post process graph runs. -1 runs it at every LOD. "
                          "The limit set on the mesh applies as well.")
    int32 postProcessMaxLod_ = -1;
    ROCKS_SETTER(AssignPostProcessMaxLod, postProcessMaxLod_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnStartValueAssigned", Name = "animationToPlay", Edit,
                   Category = "Animation", EnableIf = "enableAnimation")
    SoftObjectRef<AnimationAsset> animationToPlay_;
    ROCKS_SETTER(AssignAnimationToPlay, animationToPlay_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnStartValueAssigned", Name = "initialLooping", Edit,
                   Category = "Animation", EnableIf = "enableAnimation")
    bool initialLooping_ = true;
    ROCKS_SETTER(AssignInitialLooping, initialLooping_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnStartValueAssigned", Name = "initialPlaying", Edit,
                   Category = "Animation", EnableIf = "enableAnimation")
    bool initialPlaying_ = true;
    ROCKS_SETTER(AssignInitialPlaying, initialPlaying_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnInitialPositionAssigned", Name = "initialPosition",
                   Edit, Category = "Animation", EnableIf = "enableAnimation",
                   Help = "Start position in seconds. For an animation blend, 0 is the start and "
                          "1 is the end.")
    float initialPosition_ = 0.0f;
    ROCKS_SETTER(AssignInitialPosition, initialPosition_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnStartValueAssigned", Name = "initialPlayRate", Edit,
                   Advanced, Category = "Animation", EnableIf = "enableAnimation")
    float initialPlayRate_ = 1.0f;
    ROCKS_SETTER(AssignInitialPlayRate, initialPlayRate_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnStartValueAssigned", Name = "initialBlendInput",
                   Edit, Category = "Animation", EnableIf = "enableAnimation",
                   Help = "Axis values an animation blend starts with. Clips ignore it.")
    Vec2 initialBlendInput_;
    ROCKS_SETTER(AssignInitialBlendInput, initialBlendInput_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "globalAnimRateScale", Edit, Advanced, Category = "Animation",
                   EnableIf = "enableAnimation", Min = 0,
                   Help = "Speed scale of every animation on this mesh.")
    float globalAnimRateScale_ = 1.0f;
    ROCKS_SETTER(AssignGlobalAnimRateScale, globalAnimRateScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnSlotLayersAssigned", Name = "slotLayers", Edit,
                   Category = "Animation", EnableIf = "enableAnimation",
                   Help =
                       "Animation slots applied over the pose, in order. Leave it empty to apply "
                       "DefaultSlot to the whole body.")
    Array<AnimationSlotLayer> slotLayers_;
    ROCKS_SETTER(AssignSlotLayers, slotLayers_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "rootMotionMode", Edit, Category = "Animation",
                   EnableIf = "enableAnimation",
                   Help = "What to do with movement of the root bone. By default only animation "
                          "compositions move the actor.")
    rocks::RootMotionMode rootMotionMode_ = rocks::RootMotionMode::AnimationCompositionsOnly;
    ROCKS_SETTER(AssignRootMotionMode, rootMotionMode_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAttributeRootMotionAssigned",
                   Name = "attributeRootMotion", Edit, Category = "Animation",
                   EnableIf = "enableAnimation",
                   Help = "Moves the actor by the RootMotionDelta attribute that a control rig "
                          "writes on the root bone. Velocity stays smooth when poses are skipped.")
    rocks::AttributeRootMotion attributeRootMotion_ = rocks::AttributeRootMotion::Off;
    ROCKS_SETTER(AssignAttributeRootMotion, attributeRootMotion_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "pauseAnims",
                   Edit, Advanced, Category = "Animation", EnableIf = "enableAnimation")
    bool pauseAnims_ = false;
    ROCKS_SETTER(AssignPauseAnims, pauseAnims_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnAnimationFieldAssigned", Name = "enableAnimation",
                   Edit, Advanced, Category = "Animation",
                   Help = "Runs the built-in animation when the component ticks. Off means another "
                          "system poses the mesh.")
    bool enableAnimation_ = true;
    ROCKS_SETTER(AssignEnableAnimation, enableAnimation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "useRefPoseOnInitAnim", Edit, Advanced, Category = "Animation",
                   EnableIf = "enableAnimation")
    bool useRefPoseOnInitAnim_ = false;
    ROCKS_SETTER(AssignUseRefPoseOnInitAnim, useRefPoseOnInitAnim_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "allowAnimCurveEvaluation", Edit, Advanced, Category = "Skeletal Mesh")
    bool allowAnimCurveEvaluation_ = true;
    ROCKS_SETTER(AssignAllowAnimCurveEvaluation, allowAnimCurveEvaluation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "propagateCurvesToFollowers", Edit, Category = "Leader Pose Component")
    bool propagateCurvesToFollowers_ = false;
    ROCKS_SETTER(AssignPropagateCurvesToFollowers, propagateCurvesToFollowers_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "suppressNotifyEventDispatch", Edit, Category = "Skeletal Mesh")
    bool suppressNotifyEventDispatch_ = false;
    ROCKS_SETTER(AssignSuppressNotifyEventDispatch, suppressNotifyEventDispatch_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "noSkeletonUpdate", Edit, Advanced, Category = "Skeletal Mesh",
                   Help = "Skips ticking and bone refresh.")
    bool noSkeletonUpdate_ = false;
    ROCKS_SETTER(AssignNoSkeletonUpdate, noSkeletonUpdate_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "forceRefPose")
    bool forceRefPose_ = false;
    ROCKS_SETTER(AssignForceRefPose, forceRefPose_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "kinematicBonesUpdateType", Edit, Advanced, Category = "Skeletal Mesh")
    rocks::KinematicBonesUpdateToPhysics kinematicBonesUpdateType_ =
        rocks::KinematicBonesUpdateToPhysics::SkipSimulatingBones;
    ROCKS_SETTER(AssignKinematicBonesUpdateType, kinematicBonesUpdateType_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "physicsTransformUpdateMode", Edit, Category = "Physics")
    rocks::PhysicsTransformUpdateMode physicsTransformUpdateMode_ =
        rocks::PhysicsTransformUpdateMode::SimulationUpdatesComponentTransform;
    ROCKS_SETTER(AssignPhysicsTransformUpdateMode, physicsTransformUpdateMode_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "updateOverlapsOnAnimationFinalize", Edit, Advanced, Category = "Physics")
    bool updateOverlapsOnAnimationFinalize_ = true;
    ROCKS_SETTER(AssignUpdateOverlapsOnAnimationFinalize, updateOverlapsOnAnimationFinalize_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "enablePhysicsOnDedicatedServer", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool enablePhysicsOnDedicatedServer_ = true;
    ROCKS_SETTER(AssignEnablePhysicsOnDedicatedServer, enablePhysicsOnDedicatedServer_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "updateMeshWhenKinematic", Edit, Advanced, Category = "Skeletal Mesh")
    bool updateMeshWhenKinematic_ = false;
    ROCKS_SETTER(AssignUpdateMeshWhenKinematic, updateMeshWhenKinematic_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "updateJointsFromAnimation", Edit, Advanced, Category = "Skeletal Mesh")
    bool updateJointsFromAnimation_ = false;
    ROCKS_SETTER(AssignUpdateJointsFromAnimation, updateJointsFromAnimation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "disableRigidBodyAnimNode", Edit, Category = "Physics")
    bool disableRigidBodyAnimNode_ = false;
    ROCKS_SETTER(AssignDisableRigidBodyAnimNode, disableRigidBodyAnimNode_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "disableAnimDynamicsAnimNode", Edit, Category = "Physics")
    bool disableAnimDynamicsAnimNode_ = false;
    ROCKS_SETTER(AssignDisableAnimDynamicsAnimNode, disableAnimDynamicsAnimNode_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "deferKinematicBoneUpdate", Edit, Advanced, Category = "Skeletal Mesh")
    bool deferKinematicBoneUpdate_ = false;
    ROCKS_SETTER(AssignDeferKinematicBoneUpdate, deferKinematicBoneUpdate_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPhysicsFieldAssigned",
                   Name = "enablePerPolyCollision", Edit, Advanced, Category = "Skeletal Mesh")
    bool enablePerPolyCollision_ = false;
    ROCKS_SETTER(AssignEnablePerPolyCollision, enablePerPolyCollision_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "skipKinematicUpdateWhenInterpolating", Edit, Advanced,
                   Category = "Optimization")
    bool skipKinematicUpdateWhenInterpolating_ = false;
    ROCKS_SETTER(AssignSkipKinematicUpdateWhenInterpolating, skipKinematicUpdateWhenInterpolating_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "skipBoundsUpdateWhenInterpolating", Edit, Advanced,
                   Category = "Optimization")
    bool skipBoundsUpdateWhenInterpolating_ = false;
    ROCKS_SETTER(AssignSkipBoundsUpdateWhenInterpolating, skipBoundsUpdateWhenInterpolating_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnClothFieldAssigned", Name = "allowClothActors",
                   Edit, Category = "Clothing",
                   Help = "Creates cloth simulation for the mesh clothing.")
    bool allowClothActors_ = true;
    ROCKS_SETTER(AssignAllowClothActors, allowClothActors_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "disableClothSimulation", Edit, Category = "Clothing",
                   Help = "Keeps the cloth at its skinned pose without simulating.")
    bool disableClothSimulation_ = false;
    ROCKS_SETTER(AssignDisableClothSimulation, disableClothSimulation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "collideWithEnvironment", Edit, Category = "Clothing",
                   Help = "Collides the cloth with nearby static geometry.")
    bool collideWithEnvironment_ = false;
    ROCKS_SETTER(AssignCollideWithEnvironment, collideWithEnvironment_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "forceCollisionUpdate", Edit, Category = "Clothing",
                   Help = "Gathers external cloth collision every frame.")
    bool forceCollisionUpdate_ = false;
    ROCKS_SETTER(AssignForceCollisionUpdate, forceCollisionUpdate_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "clothVelocityScale", Edit, Category = "Clothing", Min = 0, Max = 1,
                   Help = "Share of the component velocity the cloth inherits.")
    float clothVelocityScale_ = 1.0f;
    ROCKS_SETTER(AssignClothVelocityScale, clothVelocityScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "resetAfterTeleport", Edit, Category = "Clothing",
                   Help = "Resets the cloth when a teleport threshold is crossed.")
    bool resetAfterTeleport_ = true;
    ROCKS_SETTER(AssignResetAfterTeleport, resetAfterTeleport_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "clothBlendWeight", Edit, Category = "Clothing",
                   Help = "Render blend between simulated (1) and skinned (0) cloth.")
    float clothBlendWeight_ = 1.0f;
    ROCKS_SETTER(AssignClothBlendWeight, clothBlendWeight_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "waitForParallelClothTask", Edit, Category = "Clothing",
                   Help = "Waits for the cloth task in PostPhysics so game code sees current "
                          "cloth data.")
    bool waitForParallelClothTask_ = false;
    ROCKS_SETTER(AssignWaitForParallelClothTask, waitForParallelClothTask_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnClothFieldAssigned", Name = "clothGeometryScale",
                   Edit, Category = "Clothing", Min = 0, Max = 10000,
                   Help = "Scale applied to the cloth mesh and collision when the "
                          "cloth is created.")
    float clothGeometryScale_ = 1.0f;
    ROCKS_SETTER(AssignClothGeometryScale, clothGeometryScale_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
        Name = "teleportDistanceThreshold", Edit, Category = "Clothing", Units = "Centimeters",
        Help = "Root bone move that counts as a cloth teleport. Zero or less disables it.")
    float teleportDistanceThreshold_ = 300.0f;
    ROCKS_SETTER(AssignTeleportDistanceThreshold, teleportDistanceThreshold_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "teleportRotationThreshold", Edit, Category = "Clothing",
                   Units = "Degrees",
                   Help = "Root bone rotation that counts as a cloth teleport. Zero or less "
                          "disables it.")
    float teleportRotationThreshold_ = 0.0f;
    ROCKS_SETTER(AssignTeleportRotationThreshold, teleportRotationThreshold_)

    // 편집이 쓴 뒤 아직 맞추지 않은 값이다(38.15절): 단일 재생의 시작 값(클립·반복·재생·속도·
    // 블렌드 입력), 시작 위치, 주 그래프, 그래프의 시작 값(파라미터·시드), 천 만들기 값.
    ROCKS_NATIVE() bool startValuesWait_ = false;
    ROCKS_NATIVE() bool initialPositionWaits_ = false;
    ROCKS_NATIVE() bool graphEditWaits_ = false;
    ROCKS_NATIVE() bool graphStartValuesWait_ = false;
    ROCKS_NATIVE() bool clothRecreateWaits_ = false;
    // 단일 노드 실행 상태(38.10절 — 저장하지 않는다)다.
    ROCKS_NATIVE() SoftObjectRef<AnimationAsset> currentClip_;
    ROCKS_NATIVE() SharedPtr<const AnimationClipShared> loadedClip_;
    ROCKS_NATIVE() ClipBinding clipBinding_;
    ROCKS_NATIVE() ClipBindingReport clipBindingReport_;
    ROCKS_NATIVE() bool hasClipBinding_ = false;
    ROCKS_NATIVE() bool singleNodeActive_ = false;
    // 블렌드를 처음 재생할 때 만든다. 자료가 있으면 loadedClip_은 비어 있다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshBlendPlayback> blendPlayback_;
    // 마지막에 준 블렌드 입력이다.
    ROCKS_NATIVE() Vec2 blendInput_;
    ROCKS_NATIVE() int64 blendLoops_ = 0;
    // UE proxy CurrentTime·PlayRate·bPlaying·bLooping이다. 위치의 단위는 Position과 같다.
    ROCKS_NATIVE() float clipTime_ = 0.0f;
    ROCKS_NATIVE() float clipPlayRate_ = 1.0f;
    ROCKS_NATIVE() bool clipPlaying_ = false;
    ROCKS_NATIVE() bool clipLooping_ = false;
    // 평가 local pose(메시 본 수 — 평가 목록 밖 칸은 기준 local)다.
    ROCKS_NATIVE() Array<Transform3f> clipLocal_;
    ROCKS_NATIVE() RequiredBones clipRequired_;
    ROCKS_NATIVE() int32 clipRequiredLod_ = NoClipRequiredLod;
    // 필요 본을 만들 때의 보이기 상태 세대·뺀 본(숨은 본)이다.
    ROCKS_NATIVE() uint32 clipRequiredVisibility_ = 0;
    ROCKS_NATIVE()
    rocks::VisibilityBasedPoseTick clipRequiredPoseTick_ =
        rocks::VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones;
    ROCKS_NATIVE() Array<uint16> clipExcludedBones_;
    // 필요 본을 만들 때의 FollowerRevision과, LOD 필요 본에 더한 본이다.
    ROCKS_NATIVE() uint32 clipRequiredFollowers_ = 0;
    ROCKS_NATIVE() Array<uint16> clipExtraBones_;
    // 필요 본을 만들 때의 RenderLod와, 평가하지 않고 component 변환만 채울 본이다.
    ROCKS_NATIVE() int32 clipRequiredRenderLod_ = 0;
    ROCKS_NATIVE() Array<uint16> clipComponentBones_;
    // 단일 재생이 모은 구간과, 주 재생의 이벤트를 내는 상태다(38.10절 CM7e3).
    ROCKS_NATIVE() Array<ClipEventHit> clipEventHits_;
    ROCKS_NATIVE() Array<AnimationBlendEventHit> blendEventHits_;
    ROCKS_NATIVE() SkeletalMeshClipEventChannel clipEvents_;
    // 지금 클립의 참조나 사본을 바꿀 때마다 늘어난다(Ended 처리기가 바꿨는지, 진행한 구간이 지금
    // 사본의 것인지 대조).
    ROCKS_NATIVE() uint32 clipChangeSerial_ = 0;
    ROCKS_NATIVE() RandomStream clipEventRandom_ { ClipEventRandomSeed };
    // 렌더 몫 없는 메시의 필요 본(모든 본)이다.
    ROCKS_NATIVE() Array<uint16> clipAllBones_;
    ROCKS_NATIVE() Array<float> clipCurveValues_;
    // 마지막으로 계산한 커브와 속성이다. 단일 클립과 컴포지션을 합친 값이다(없으면 비었다).
    ROCKS_NATIVE() PoseChannels clipChannels_;
    // 속성을 섞는 방식을 바꾼 프로젝트에서만 만든다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshAttributeModes> attributeModes_;
    // World의 설정 문맥에 있는 값이다. 처음 쓸 때 찾는다.
    ROCKS_NATIVE() const AnimationAttributeSettings* attributeSettings_ = nullptr;
    // component 공간에 애니메이션 pose를 썼는지다(참조 pose로 되돌릴 때 본다).
    ROCKS_NATIVE() bool clipPoseApplied_ = false;
    // component 공간의 pose가 ShownLocalPose와 clipRequired_로 만든 것인지다. 거짓이면 참조
    // pose에서 관성 블렌드를 시작한다(Docs/Design/AnimationComposition 7.4절).
    ROCKS_NATIVE() bool clipLocalShown_ = false;

    // 다음 Tick과 지금 Tick의 step이다(Docs/Design/AnimationBudget 2.4절).
    ROCKS_NATIVE() PoseUpdateStep nextPoseStep_;
    ROCKS_NATIVE() PoseUpdateStep poseStep_;
    // nextPoseStep_을 바깥이 정했다.
    ROCKS_NATIVE() bool hasNextPoseStep_ = false;
    // 이번 Tick의 step을 화면 크기로 정했다.
    ROCKS_NATIVE() bool isPoseStepFromRate_ = false;
    // 화면 크기로 정하는 간격이다. 처음 쓸 때 만든다.
    ROCKS_NATIVE() UniquePtr<PoseUpdateRate> poseUpdateRate_;
    // 보간하는 동안 보이는 pose다. 처음 보간할 때 만든다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshShownPose> shownPose_;
    // 다른 컴포넌트가 주는 pose다. 주는 동안에만 있다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshGivenPose> givenPose_;
    // 다음 계산은 step과 상관없이 바로 하고 보간하지 않는다.
    ROCKS_NATIVE() bool needsFreshPose_ = false;
    // step이 건너뛴 계산이 남아 있다.
    ROCKS_NATIVE() bool posePending_ = false;
    // 이번 Tick은 step이 계산을 건너뛰어 pose가 그대로다.
    ROCKS_NATIVE() bool holdsPose_ = false;
    // 이번 Tick의 보이는 pose로는 물리 body를 옮기지 않는다(skipKinematicUpdateWhenInterpolating).
    ROCKS_NATIVE() bool keepsBodyPose_ = false;

    // 애니메이션 그래프 재생 상태다(처음 쓸 때 만든다 — Docs/Design/AnimationGraph 15.5절).
    ROCKS_NATIVE() UniquePtr<SkeletalMeshGraphPlayback> graphPlayback_;
    // 그래프의 로드 자리를 쥐고 있는지다: 등록되어 있고 모드가 AnimationGraph인 동안.
    ROCKS_NATIVE() bool holdsGraph_ = false;
    // 후처리 그래프의 상태다(처음 쓸 때 만들고 없애지 않는다 — Docs/Design/AnimationGraph 19.9절).
    ROCKS_NATIVE() UniquePtr<SkeletalMeshPostProcess> postProcess_;

    // 컴포지션 재생 상태다(처음 재생할 때 만든다 — Docs/Design/AnimationComposition 6.9절).
    ROCKS_NATIVE() UniquePtr<SkeletalMeshAnimationCompositions> animationCompositions_;
    // 관성 블렌드를 처음 쓸 때 만든다. 마지막으로 pose를 평가한 뒤 흐른 시간(초)은 그 전에도 센다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshInertialPose> inertialPose_;
    ROCKS_NATIVE() double secondsSincePose_ = 0.0;
    // 마지막 시간 진행의 결과와, 스스로 진행한 Tick의 움직임이다. 뒤의 것은 다음
    // AdvanceRootMotion이 가져가거나 다음에 스스로 진행할 때 버린다.
    ROCKS_NATIVE() SkeletalMeshAnimationAdvance animationAdvance_;
    ROCKS_NATIVE() Optional<Transform3f> keptRootMotion_;
    // 자세의 속성이 낸 움직임이다. attributeRootMotion을 켜고 처음 시간을 진행할 때 만든다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshAttributeMotion> attributeMotion_;
    // 위 움직임이 나온 재생이다(8.6절). 아직 내놓지 않은 것도 들어 있고, 내놓은 뒤에만 보인다.
    ROCKS_NATIVE() AnimationCompositionRootMotionSourceList rootMotionSources_;
    ROCKS_NATIVE() bool offersRootMotionSources_ = false;
    ROCKS_NATIVE() uint64 rootMotionSourcesSerial_ = 0;
    // 목록을 보이고 번호를 올린다.
    void ShowRootMotionSources() noexcept;
    // 목록을 감춘다. 갖고 있는 움직임의 항목은 남긴다.
    void HideRootMotionSources() noexcept;
    void ForgetRootMotionSources() noexcept;
    // 내놓을 움직임에 맞춰 목록을 보이거나 비우고 그대로 돌려준다.
    Optional<Transform3f> OfferRootMotion(const Optional<Transform3f>& motion) noexcept;
    // 시간을 진행하거나 그 이벤트를 내는 중이어서 시간을 다시 진행할 수 없는지다.
    bool IsAdvancingAnimation() const noexcept;
    // 그래프의 조건과 전이 요청이 보는 시계(초)다. 편집 World에서는 컴포넌트가 진행한 시간의
    // 합이다. 계약: World에 있다.
    double AnimationClockSeconds() const noexcept;
    // 이 컴포넌트가 진행한 시간의 합이다. 되돌리면 남은 전이 요청의 시각이 미래가 되므로 늘기만
    // 한다.
    ROCKS_NATIVE() double tickedSeconds_ = 0.0;

    // 마지막으로 스스로 시간을 진행한 Tick의 World 프레임이다.
    static constexpr uint64 NoTickFrame = NumericLimits<uint64>::Max();
    ROCKS_NATIVE() uint64 tickAdvancedFrame_ = NoTickFrame;
    // 시간을 진행하거나 그 이벤트를 내는 중이다. 처리기가 시간을 다시 진행하지 못하게 한다.
    ROCKS_NATIVE() bool isAnimationBusy_ = false;
    // AdvanceInEditor나 DebugRestartAnimation이 도는 중이다.
    ROCKS_NATIVE() bool isAdvancingInEditor_ = false;
    // root motion으로 옮길 수 없는 Actor라는 Warning을 이미 남겼는지다(컴포넌트마다 한 번).
    ROCKS_NATIVE() bool rootMotionBlockedReported_ = false;
    // EvaluateAnimationBones의 작업 버퍼다(처음 부를 때 만든다).
    ROCKS_NATIVE() UniquePtr<SkeletalMeshBoneQuery> boneQuery_;

    // 편집 미리 보기가 옮긴 본이다. 비면 다음 평가가 없앤다. 에디터 데이터가 없는 빌드에서는 늘
    // null이다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshPreviewPose> previewPose_;
    // 밖에서 받은 자세를 보이는 중이면 있다. 에디터 데이터가 없는 빌드에서는 늘 null이다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshDebugPose> debugPose_;
    // 편집기가 덮은 커브다. 덮지 않거나 에디터 데이터가 없는 빌드면 null이다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshDebugCurves> debugCurves_;
    // 가산 블렌드의 미리 보기 바탕이다. 주지 않았거나 에디터 데이터가 없는 빌드면 null이다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshPreviewBase> previewBase_;
    // slotLayers 대신 쓸 레이어다. 미리 보기 슬롯이 없거나 에디터 데이터가 없는 빌드면 비어 있다.
    ROCKS_NATIVE() Array<AnimationSlotLayer> previewSlotLayers_;
    // morph override(UE transient MorphTargetCurves — 저장하지 않는다)다. 같은 순서의 이름·값이다.
    ROCKS_NATIVE() Array<Name> morphOverrideNames_;
    ROCKS_NATIVE() Array<float> morphOverrideValues_;
    // RefreshMorphTargets가 앞의 가중치와 견줄 때 쓰는 임시 배열이다.
    ROCKS_NATIVE() Array<float> previousMorphWeights_;
    // 래그돌 물리 상태(9.5절 상태 표)다: body handle·뼈 번호·무게·시뮬레이션 표지·생성
    // scale(physics asset body 순), constraint handle, 생성 때 선형 한계 scale, 루트 body와 그 기준
    // 컴포넌트 transform(UE RootBodyData), bBlendPhysics다. body 값은 GetPhysicsAsset() 사본에서
    // 읽는다(사본이 바뀌면 물리 상태를 곧바로 다시 만든다).
    ROCKS_NATIVE() Array<PhysicsBodyHandle> bodies_;
    ROCKS_NATIVE() Array<int32> bodyBones_;
    ROCKS_NATIVE() Array<float> bodyWeights_;
    ROCKS_NATIVE() Array<bool> bodySimulating_;
    ROCKS_NATIVE() Array<Vec3d> bodyScales_;
    // body마다 실행 값(UE body instance 값)이다. 생성 때 body 값에 컴포넌트 값을 겹친 값이고
    // handle이 없는 body는 기본값이다. simulatePhysics는 body 전환과 함께 바꾼다(9.5절 PH9d3a).
    ROCKS_NATIVE() Array<BodySettings> bodyInstanceSettings_;
    // body마다 장면에 넣은 재질 값이다(handle이 없는 body는 기본값 — 접촉 값만 바꿀 때 밀도·질량
    // 거듭제곱을 둔다, 9.9.12절).
    ROCKS_NATIVE() Array<BodyMaterial> bodySceneMaterials_;
    // body override 요청 상태(9.9.12절 PH9e13b)다: 요청한 physics asset 사본, 서로 다른 override
    // 에셋과 그 값·상태(SkeletalMeshBodyOverrides.cpp BodyOverrideState), body마다 에셋 번호(없으면
    // NoBodyOverride).
    static constexpr int32 NoBodyOverride = -1;
    ROCKS_NATIVE() SharedPtr<const PhysicsAssetShared> bodyOverrideSource_;
    ROCKS_NATIVE() Array<AssetId> bodyOverrideAssets_;
    ROCKS_NATIVE() Array<BodyMaterial> bodyOverrideValues_;
    ROCKS_NATIVE() Array<uint8> bodyOverrideStates_;
    ROCKS_NATIVE() Array<int32> bodyOverrideIndices_;
    ROCKS_NATIVE() Array<PhysicsConstraintHandle> constraints_;
    ROCKS_NATIVE() double constraintScale_ = 1.0;
    // constraint instance 프로필 값이다(UE FConstraintInstance::ProfileInstance — 에셋 순,
    // constraints_와 같은 길이). 선형 한계는 scale 전 값이다.
    ROCKS_NATIVE() Array<ConstraintProfileValues> constraintValues_;
    ROCKS_NATIVE() int32 rootBody_ = NoPhysicsBody;
    ROCKS_NATIVE() Transform transformToRoot_;
    // 뼈 body와 마지막으로 맞춘 월드 위치·회전이다(BodyReferencePose — PhysicsModule 11.3.3절).
    ROCKS_NATIVE() Vec3d bodyReferenceLocation_ = Vec3d::Zero();
    ROCKS_NATIVE() Quatd bodyReferenceRotation_ = Quatd::Identity();
    ROCKS_NATIVE() bool blendPhysics_ = false;
    // 뼈 → body 번호(없으면 NoPhysicsBody — 생성 때 만든다)다.
    ROCKS_NATIVE() Array<int32> boneBodies_;
    // 섞기 전 애니메이션 pose다. poseBlended_면 componentSpace_에 섞기 결과가 있고 이 값이
    // 애니메이션 pose다(pose를 쓰는 쪽이 쓰면 거짓).
    ROCKS_NATIVE() Array<Transform3f> animationPose_;
    ROCKS_NATIVE() bool poseBlended_ = false;
    // 섞기 작업 배열(local·월드 캐시·캐시 유효 — 재사용)이다.
    ROCKS_NATIVE() Array<Transform3d> blendLocal_;
    ROCKS_NATIVE() Array<Transform3d> blendWorld_;
    ROCKS_NATIVE() Array<bool> blendWorldReady_;
    ROCKS_NATIVE() bool endPhysicsRegistered_ = false;
    // 이번 Tick이 마무리를 end physics로 미뤘는지다(Tick 앞에서 정한다 — 9.5절 6).
    ROCKS_NATIVE() bool poseFinalizeDeferred_ = false;
    // per-poly 원천 없음 Warning을 이미 남겼는지다(컴포넌트마다 한 번 — 9.9.1절 PH9e2b2).
    ROCKS_NATIVE() bool perPolyUnavailableReported_ = false;
    // per-poly weld 거부 Warning을 이미 남겼는지다(컴포넌트마다 한 번).
    ROCKS_NATIVE() bool perPolyWeldReported_ = false;
    // per-poly 갱신 실패 Warning을 이미 남겼는지다(성공하면 다시 알릴 수 있게 되돌린다).
    ROCKS_NATIVE() bool perPolySkinningReported_ = false;
    // per-poly body 생성 scale이다(UE UpdateRigidBodyScaling이 per-poly에서 return — 9.9.1절).
    ROCKS_NATIVE() Vec3d perPolyScale_ = Vec3d(1.0, 1.0, 1.0);
    // per-poly skinning 작업 배열(메시 본 순 번호·행렬, skinning한 정점 — 재사용)이다.
    ROCKS_NATIVE() Array<uint16> perPolyBones_;
    ROCKS_NATIVE() Array<SkinningMatrix> perPolyMatrices_;
    ROCKS_NATIVE() Array<Vec3d> perPolyVertices_;
    // 천 실행 값(13.3.1절 — 저장하지 않는다)이다: 최대 거리 배율, 다음 진행 teleport 모드, 앞 루트
    // 본 월드 행렬, 정지 표지.
    ROCKS_NATIVE() float clothMaxDistanceScale_ = 1.0f;
    ROCKS_NATIVE() ClothTeleportMode clothTeleportMode_ = ClothTeleportMode::None;
    ROCKS_NATIVE() Mat4d prevRootBoneMatrix_ = Mat4d::Identity();
    ROCKS_NATIVE() bool clothingSimulationSuspended_ = false;
    // 천이 leader에 묶여 있는지다(UE bBindClothToLeaderComponent — 13.5.1절, 저장하지 않는다).
    ROCKS_NATIVE() bool bindClothToLeader_ = false;
    // 천 인스턴스(13.3.5절 — 없으면 천 없음)와 천 결과(메시 천 데이터 번호 순, 13.3.8절)다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshClothInstance> clothInstance_;
    ROCKS_NATIVE() Array<ClothSimResult> clothData_;
    // 천 결과 되돌림 수와 마지막 되돌림이 teleport·reset 진행이었는지다(렌더 갱신 — 14.3절).
    ROCKS_NATIVE() uint64 clothResultRevision_ = 0;
    ROCKS_NATIVE() bool clothResultTeleported_ = false;
    // 외부 충돌 다시 모으기 표지와 대기 teleport다(UE bPendingClothTransformUpdate·
    // PendingTeleportType — 13.4.1절).
    ROCKS_NATIVE() bool pendingClothTransformUpdate_ = false;
    ROCKS_NATIVE() TeleportMode pendingClothTeleport_ = TeleportMode::None;
    // 천 충돌 원천 목록(처음 추가 때 만든다 — 13.4.3절)과 pose 확정 알림(13.4.2절)이다.
    ROCKS_NATIVE() UniquePtr<SkeletalMeshClothSources> clothSources_;
    ROCKS_NATIVE() MulticastDelegate<void()> boneTransformsFinalized_;
    // Tick을 기다리는 컴포넌트들이다(WaitForAnimationInputs).
    ROCKS_NATIVE() AnimationTickPrerequisites waitedInputs_;
    // 자리가 모자라 기다리지 못하는 컴포넌트가 있다고 알렸다.
    ROCKS_NATIVE() bool warnedTooManyInputs_ = false;
    // PoseView가 준 본의 목록이다(FollowedBones).
    ROCKS_NATIVE() mutable Array<uint16> followedBones_;
};

} // namespace rocks
