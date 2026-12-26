#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Collision/ConstraintDrives.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <PhysicsAssets/PhysicsAsset/PhysicalAnimationData.h>
#include <World/Component.h>
#include <Core/Delegate.h>
#include <World/Physics/PhysicsBodyHandle.h>
#include <World/Physics/PhysicsConstraintDesc.h>
#include <World/Physics/PhysicsConstraintHandle.h>
#include <World/Physics/TeleportMode.h>

namespace rocks {

class SkeletalMeshComponent;
struct PhysicsAssetShared;

// skeletal 메시 body를 애니메이션 pose 쪽으로 끄는 컴포넌트다(UE UPhysicalAnimationComponent —
// Docs/Design/EngineRuntime 36.11절). body마다 숨은 kinematic 끝점(anchor)을 애니메이션 자리에 두고
// drive constraint로 body를 끌어, 시뮬레이션하는 래그돌이 애니메이션을 따라가게 한다(맞으면
// 흔들리고 다시 자세로 돌아오는 캐릭터).
//
// - 대상: SetSkeletalMeshComponent로 정한 SkeletalMeshComponent 하나다. 그 메시의 physics asset
//   사본에 있는 body 이름으로 drive 값을 넣는다(Apply 셋). drive 목록은 저장하지 않는다(실행 중
//   OnStart 등에서 넣는다).
// - Apply는 drive 값을 목록에 넣고 body를 깨운 뒤 갱신 대기를 세운다. constraint는 다음 Tick에
//   만든다(애니메이션이 끝난 뒤 목표를 잡는다). Tick마다 anchor를 애니메이션 목표로 옮긴다
//   (isLocalSimulation이면 부모 body 기준 local 목표 — 각 drive만 뜻이 있다).
// - 메시가 순간이동하면 통지 안에서 anchor를 바로 TeleportPhysics로 옮긴다(UE OnTeleport).
// - 메시의 physics asset 사본이 아직 없으면(비동기 로드) Apply를 대기 목록에 넣고 성공한다.
//   사본이 생긴 뒤 Tick이 넣은 순서대로 다시 부른다(ERD120).
// - Tick: PrePhysics, 멈춤 중에도, 메시 Tick 뒤.
//
// 사용 예(OnStart):
//   world.With<PhysicalAnimationComponent>(animation, [&](PhysicalAnimationComponent& value)
//   noexcept {
//       (void)value.SetSkeletalMeshComponent(mesh);
//       PhysicalAnimationData data;
//       data.orientationStrength = 1000.0f;
//       data.angularVelocityStrength = 100.0f;
//       (void)value.ApplyPhysicalAnimationSettingsBelow(spine, data);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Physical Animation", Category = "Physics")
class ROCKS_WORLDINTEGRATION_API PhysicalAnimationComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    // UE가 회전 drive 값에 곱하는 Chaos 배율이다(AngularDriveStiffnessScale·
    // AngularDriveDampingScale — ERD119, 장면이 한 번 더 곱한다).
    static constexpr double AngularDriveScale = 1.5;
    // 선형 drive Chaos 배율이다(LinearDriveStiffnessScale·LinearDriveDampingScale).
    static constexpr double LinearDriveScale = 1.0;
    // strengthMultiplier 기본값이다(UE StrengthMultiplyer 1). 저장값이 잘못되면 이 값으로 되돌린다.
    static constexpr float DefaultStrengthMultiplier = 1.0f;

    explicit PhysicalAnimationComponent(Allocator& allocator) noexcept;

    // --- 설정(36.11절) ---

    float StrengthMultiplier() const noexcept {
        return strengthMultiplier_;
    }

    // 모든 drive 강도·최대 힘에 곱하는 배율이다(UE SetStrengthMultiplyer). constraint가 있는
    // body마다 drive를 바로 다시 넣는다. 오류: 음수·비유한 InvalidArgument(값 그대로).
    Result<void> SetStrengthMultiplier(float multiplier) noexcept;

    // 구동하는 skeletal 메시 컴포넌트다(없으면 null handle).
    ObjectHandle DrivenMesh() const noexcept {
        return skeletalMeshComponent_.Handle();
    }

    // 구동할 메시를 바꾼다(UE SetSkeletalMeshComponent). 옛 메시 연결을 떼고 drive 목록·Apply 대기
    // 목록을 비우고 constraint·anchor를 놓은 뒤, 시작 뒤(OnAwake를 지난 뒤)면 새 메시에 연결한다.
    // null이면 떼기만 한다. 오류: SkeletalMeshComponent가 아닌 handle InvalidArgument(상태 그대로).
    Result<void> SetSkeletalMeshComponent(ObjectHandle mesh) noexcept;

    // --- drive 넣기(UE ApplyPhysicalAnimationSettings·…Below·ApplyPhysicalAnimationProfileBelow)
    // ---
    //
    // 공통 오류: 메시가 없으면 WrongContext, data 강도·최대 힘이 음수·비유한이면 InvalidArgument,
    // 할당 실패. 메시에 physics asset 사본이 아직 없으면 부름을 대기 목록에 넣고 성공한다.

    // bodyName body의 drive 값을 넣는다(같은 이름 항목을 덮고 없으면 끝에 더한다). None은 아무것도
    // 하지 않는다. 오류: None이 아닌 이름이 사본에 없으면 NotFound.
    Result<void> ApplyPhysicalAnimationSettings(Name bodyName,
                                                const PhysicalAnimationData& data) noexcept;

    // bodyName body(includeSelf면 자신 포함)와 그 아래 body마다 같은 drive 값을 넣는다. bodyName
    // None은 모든 body다. 오류: None이 아닌 이름이 사본에 없으면 NotFound.
    Result<void> ApplyPhysicalAnimationSettingsBelow(Name bodyName,
                                                     const PhysicalAnimationData& data,
                                                     bool includeSelf = true) noexcept;

    // 같은 순회에서 body의 physical animation 프로필 profileName 값을 넣는다. 프로필이 없는 body는
    // clearNotFound면 기본값(모든 강도 0)을 넣고 아니면 건너뛴다. 오류: None이 아닌 시작 이름이
    // 사본에 없으면 NotFound.
    Result<void> ApplyPhysicalAnimationProfileBelow(Name bodyName, Name profileName,
                                                    bool includeSelf = true,
                                                    bool clearNotFound = false) noexcept;

    // body 목표 월드 transform이다(UE GetBodyTargetTransform). drive가 있고 anchor가 있으면 anchor
    // 지금 자리(scale 1), 아니면 메시 뼈 월드 transform, 뼈·메시가 없으면 단위다.
    Transform GetBodyTargetTransform(Name bodyName) const noexcept;

    // --- 상태 읽기(진단·시험) ---

    // drive 목록이다(넣은 순서 — 항목은 지워지지 않는다, ERD118).
    Span<const PhysicalAnimationData> Drives() const noexcept {
        return drives_.View();
    }

    // 사본을 기다리는 Apply 수다.
    usize PendingApplyCount() const noexcept {
        return pendingApplies_.Size();
    }

    // 다음 Tick에 constraint를 갱신하는지다(UE bPhysicsEngineNeedsUpdating).
    bool NeedsPhysicsUpdate() const noexcept {
        return needsUpdate_;
    }

    // drive 항목 index의 anchor·constraint handle이다(없으면 빈 handle).
    PhysicsBodyHandle AnchorBody(usize index) const noexcept;
    PhysicsConstraintHandle DriveConstraint(usize index) const noexcept;

    // drive 값에서 장면 constraint drive 묶음을 만든다(UE SetMotorStrength — 36.11절): slerp 회전
    // drive(강도 × multiplier × AngularDriveScale, 최대 힘 × multiplier), 선형 X·Y·Z
    // drive(local이면 0), 가속도 방식, solverValues 거짓.
    static ConstraintDrives MotorDrives(const PhysicalAnimationData& data,
                                        float multiplier) noexcept;

    // body를 anchor로 끄는 constraint 값이다(UE UpdatePhysicsEngineImp — 36.11절): child = body,
    // parent = anchor, 두 frame 단위, 모든 축 Free, 충돌 끔 없음, drive는 MotorDrives, 끊김 없음.
    static PhysicsConstraintDesc DriveConstraintDesc(PhysicsBodyHandle body,
                                                     PhysicsBodyHandle anchor,
                                                     const PhysicalAnimationData& data,
                                                     float multiplier) noexcept;

    // 통지 때 옮기지 못한 메시 순간이동이 남아 있는지다(다음에 옮기는 Tick이 TeleportPhysics로
    // 옮긴다 — 차이 10항).
    bool TeleportPending() const noexcept {
        return teleportPending_;
    }

protected:
    // 시작 뒤 다시 등록되면 메시에 다시 연결한다.
    Result<void> OnRegister() noexcept override;
    // UE InitializeComponent: 메시에 연결한다.
    Result<void> OnAwake() noexcept override;
    // UE BeginDestroy: 연결을 떼고 constraint·anchor를 놓는다.
    void OnUnregister() noexcept override;
    // 사본이 생겼으면 대기 Apply를 다시 부르고, 갱신 대기면 constraint를 갱신한다.
    void OnTick(const TickContext& context) noexcept override;

    // 편집한 배율을 있는 constraint에 다시 넣는다.
    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // strengthMultiplier의 Apply다.
    void OnStrengthAssigned() noexcept;

    // Apply 종류다(대기 목록 항목).
    enum class ApplyKind : uint8 {
        Settings,
        SettingsBelow,
        ProfileBelow
    };

    // 사본을 기다리는 Apply 부름이다(인자 그대로).
    struct PendingApply {
        ApplyKind kind = ApplyKind::Settings;
        Name bodyName;
        Name profileName;
        PhysicalAnimationData data;
        bool includeSelf = true;
        bool clearNotFound = false;
    };

    // drive 항목 하나의 장면 handle이다(UE FPhysicalAnimationInstanceData).
    struct DriveInstance {
        PhysicsBodyHandle anchor;
        PhysicsConstraintHandle constraint;
    };

    // 목표 계산 결과다. NoBone은 메시에 그 뼈가 없음(건너뜀), Failed는 일시 실패(다시 시도)다.
    enum class TargetResult : uint8 {
        Ready,
        NoBone,
        Failed
    };

    Result<void> Apply(const PendingApply& call) noexcept;
    // 사본·물리 상태가 준비됐으면 넣고, 아니면 대기 목록에 넣는다.
    Result<void> ApplyOrDefer(SkeletalMeshComponent& mesh, const PendingApply& call) noexcept;
    Result<void> ApplyWithAsset(SkeletalMeshComponent& mesh, const PhysicsAssetShared& asset,
                                const PendingApply& call) noexcept;
    // drive 목록에 넣는다(UE UpdatePhysicalAnimationSettings).
    Result<void> UpdateDrive(Name bodyName, const PhysicalAnimationData& data) noexcept;
    // 메시 body를 깨우고 갱신 대기를 세운다(UE UpdatePhysicsEngine).
    void UpdatePhysicsEngine(SkeletalMeshComponent& mesh) noexcept;
    // 대기 Apply를 넣은 순서대로 다시 부른다(아직 준비 안 된 부름은 다시 대기).
    void ReplayPendingApplies(SkeletalMeshComponent& mesh) noexcept;
    // instance를 갱신한다(UE UpdatePhysicsEngineImp): 있는 constraint는 drive를 다시 넣고 없는
    // 항목은 anchor·constraint를 만든다. pose가 비면 갱신 대기를 그대로 둔다.
    void UpdateInstances(SkeletalMeshComponent& mesh) noexcept;
    // anchor를 목표로 옮긴다(UE UpdateTargetActors). 장면·메시 사본이 없거나 pose가 비어 옮기지
    // 않았으면 거짓이다.
    bool UpdateTargetActors(SkeletalMeshComponent& mesh, TeleportMode mode) noexcept;
    // drive 목표 월드 transform(scale 1)을 out에 쓴다(UE ComputeTargetTM). Failed의 Warning은
    // targetFailureReported_가 내려가 있을 때만 낸다.
    TargetResult ComputeTarget(const SkeletalMeshComponent& mesh, Span<const Transform3f> pose,
                               const Transform3d& componentWorld,
                               const PhysicalAnimationData& drive, Transform& out) noexcept;
    // local 목표용 부모 상대 pose를 localPose_에 채운다(한 번의 갱신에 한 번). 실패는 Warning
    // (targetFailureReported_ 규칙).
    bool PrepareLocalPose(const SkeletalMeshComponent& mesh) noexcept;
    void RefreshConstraintDrives() noexcept;
    void Connect() noexcept;
    void Disconnect() noexcept;
    // constraint를 먼저, 그다음 anchor를 지운다(World 철거 중이면 비우기만).
    void ReleaseInstances() noexcept;
    void OnMeshPhysicsStateChanged(ObjectHandle source, bool created) noexcept;
    void OnMeshTeleported(ObjectHandle source) noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnStrengthAssigned", Name = "strengthMultiplier",
                   Edit, Category = "Physical Animation", Min = 0,
                   Help = "Multiplies the strength of all drives.")
    float strengthMultiplier_ = DefaultStrengthMultiplier;
    ROCKS_SETTER(AssignStrengthMultiplier, strengthMultiplier_)
    ROCKS_PROPERTY(ReadOnly, Name = "skeletalMeshComponent")
    WeakObjectRef<SkeletalMeshComponent> skeletalMeshComponent_;

    // 실행 상태(저장하지 않는다 — UE도 UPROPERTY가 아니다).
    ROCKS_NATIVE() Array<PhysicalAnimationData> drives_;
    ROCKS_NATIVE() Array<DriveInstance> instances_;
    ROCKS_NATIVE() Array<PendingApply> pendingApplies_;
    ROCKS_NATIVE() bool needsUpdate_ = false;
    ROCKS_NATIVE() bool awoken_ = false;
    // instance 배열 늘리기 실패를 이미 알렸는지다(매 Tick 같은 Warning 반복 방지).
    ROCKS_NATIVE() bool growFailureReported_ = false;
    // 통지 때 옮기지 못한 순간이동이 남았는지다(차이 10항).
    ROCKS_NATIVE() bool teleportPending_ = false;
    // 목표 계산 실패를 이미 알렸는지다(모든 목표를 다시 계산하면 내린다 — 차이 11항).
    ROCKS_NATIVE() bool targetFailureReported_ = false;
    // local 목표 계산용 부모 상대 pose다(갱신마다 다시 채운다). localPoseReady_는 이번 갱신에
    // 채웠는지다.
    ROCKS_NATIVE() Array<Transform3f> localPose_;
    ROCKS_NATIVE() bool localPoseReady_ = false;
    // 구독·Tick 선행을 건 메시와 구독 handle이다.
    ROCKS_NATIVE() ObjectHandle connectedMesh_;
    ROCKS_NATIVE() DelegateHandle stateSubscription_;
    ROCKS_NATIVE() DelegateHandle teleportSubscription_;
};

} // namespace rocks
