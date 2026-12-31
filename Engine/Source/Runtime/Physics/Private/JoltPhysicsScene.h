#pragma once

#include "JoltBodyBuild.h"
#include "JoltLayers.h"
#include "JoltResponseSets.h"
#include "JoltRuntime.h"
#include "TaskJobSystem.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectHandle.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/Sync.h>
#include <World/Physics/PhysicsContactHit.h>
#include <World/Physics/PhysicsConstraintDesc.h>
#include <World/Physics/PhysicsScene.h>

// Jolt.h가 Jolt의 모든 헤더보다 먼저 와야 한다(Core.h의 설정).
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>
#include <Jolt/Physics/Collision/SimShapeFilter.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Constraints/Constraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on

namespace rocks {

class WorkerScheduler;

namespace physics {

struct SweptShape;

// Jolt body user data에 칸 번호(위 32 bit)와 세대(아래 32 bit)를 넣는다(장면·질의가 같이 쓴다).
inline constexpr uint32 UserDataIndexShift = 32;

inline JPH::uint64 PackUserData(uint32 index, uint32 generation) noexcept {
    return (static_cast<JPH::uint64>(index) << UserDataIndexShift) | generation;
}

inline uint32 UserDataIndex(JPH::uint64 userData) noexcept {
    return static_cast<uint32>(userData >> UserDataIndexShift);
}

inline uint32 UserDataGeneration(JPH::uint64 userData) noexcept {
    return static_cast<uint32>(userData);
}

// 칸에 쌓인 깨움·잠듦 전이다(7.1.19절 — 프레임마다 마지막 하나, UE EWakeEventEntry).
enum class WakeTransition : uint8 {
    None,
    Awake,
    Sleep
};

// 깨움·잠듦 이벤트 한 건이다(7.1.19절): body를 가진 컴포넌트와 마지막 전이(깨움이면 참).
struct WakeEvent {
    ObjectHandle component;
    bool awake = false;
};

// 결과 반영 한 건이다(3.4절): body를 가진 컴포넌트와 Jolt가 계산한 월드 위치(cm)·회전이다.
struct MovedBody {
    ObjectHandle component;
    Vec3d location;
    Quatd rotation;
};

// 끊김 통지 한 건이다(PhysicsModule 8.5절): 끊긴 constraint와 desc의 owner·onBroken(null 아님)이다.
struct ConstraintBrokenNotice {
    PhysicsConstraintHandle constraint;
    ObjectHandle owner;
    PhysicsConstraintBrokenFn onBroken = nullptr;
};

// PhysicsScene의 Jolt 구현이다(Docs/Design/PhysicsModule 2장, 7.1.1절). Jolt PhysicsSystem·임시
// 할당기·job 시스템·층 판정 객체를 소유하고, 만드는 동안 Jolt 공유 자원 참조(JoltRuntimeLease)를
// 쥔다. 파괴는 남은 Task가 끝나기를 기다린 뒤 Jolt 객체를 정리하고 마지막에 참조를 놓는다.
//
// 스레드: World의 게임 스레드 전용이다(Step 동안 Jolt가 job을 scheduler worker에서 돌린다).
class JoltPhysicsScene final : public PhysicsScene {
public:
    // 설정으로 장면을 만든다. scheduler는 빌린다(nullptr이면 job을 제출 thread에서 실행).
    // 오류: 설정 검증 실패·Jolt 버전 불일치(InvalidArgument), 할당 실패(OutOfMemory).
    static Result<UniquePtr<JoltPhysicsScene>> Create(Allocator& allocator,
                                                      const PhysicsSettings& settings,
                                                      WorkerScheduler* scheduler) noexcept;

    ~JoltPhysicsScene() override;

    PhysicsSceneStats Stats() const noexcept override;
    Result<PhysicsBodyHandle> CreateBody(const BodyCreateDesc& desc) noexcept override;
    Result<void> CreateBodies(Span<const BodyCreateDesc> descs,
                              Span<PhysicsBodyHandle> out) noexcept override;
    Result<void> SetBodyIndex(PhysicsBodyHandle body, int32 index) noexcept override;
    Result<int32> BodyIndex(PhysicsBodyHandle body) const noexcept override;
    void DestroyBody(PhysicsBodyHandle body) noexcept override;
    void SetBodyTransform(PhysicsBodyHandle body, const Transform& worldTransform,
                          TeleportMode mode) noexcept override;
    void SetBodyMotion(PhysicsBodyHandle body, BodyMotion motion, bool wake) noexcept override;
    void SetBodyCollision(PhysicsBodyHandle body,
                          const ResolvedCollision& collision) noexcept override;
    Result<void> SetBodyGeometry(PhysicsBodyHandle body,
                                 Span<const BodyShapeElement> geometry) noexcept override;
    Result<void> ReplaceDeformableVertices(PhysicsBodyHandle body,
                                           Span<const Vec3d> vertices) noexcept override;
    Result<void> ReplaceHeightfield(PhysicsBodyHandle body, ObjectHandle part, usize elementIndex,
                                    SharedPtr<HeightfieldData> data) noexcept override;
    Result<void> WeldBody(PhysicsBodyHandle root, const BodyWeldDesc& child) noexcept override;
    void UnweldBody(PhysicsBodyHandle root, ObjectHandle child) noexcept override;
    Result<PhysicsConstraintHandle>
    CreateConstraint(const PhysicsConstraintDesc& desc) noexcept override;
    void DestroyConstraint(PhysicsConstraintHandle constraint) noexcept override;
    Result<void> SetConstraintLimits(PhysicsConstraintHandle constraint,
                                     const ConstraintLimits& limits) noexcept override;
    Result<void> SetConstraintFrames(PhysicsConstraintHandle constraint,
                                     const Transform& childFrame,
                                     const Transform& parentFrame) noexcept override;
    Result<void> SetConstraintDisableCollision(PhysicsConstraintHandle constraint,
                                               bool disable) noexcept override;
    Result<ConstraintState>
    ReadConstraint(PhysicsConstraintHandle constraint) const noexcept override;
    Result<void> SetConstraintDrives(PhysicsConstraintHandle constraint,
                                     const ConstraintDrives& drives) noexcept override;
    Result<void> SetConstraintBreak(PhysicsConstraintHandle constraint,
                                    const ConstraintBreakSettings& breaking) noexcept override;
    Result<PhysicsBodyHandle> CreateAnchorBody(const Transform& worldTransform) noexcept override;
    Result<void> DisableBodyPairCollision(PhysicsBodyHandle first,
                                          PhysicsBodyHandle second) noexcept override;
    void EnableBodyPairCollision(PhysicsBodyHandle first,
                                 PhysicsBodyHandle second) noexcept override;
    Result<void> SetEndPhysicsCallback(ObjectHandle component, bool enabled) noexcept override;
    void SetFixedStepLoop(bool inside) noexcept override {
        inFixedStepLoop_ = inside;
    }
    Result<void> MarkDeferredKinematicUpdate(ObjectHandle component, TeleportMode teleport,
                                             bool needsSkinning) noexcept override;
    void ClearDeferredKinematicUpdate(ObjectHandle component) noexcept override;
    bool HasDeferredKinematicUpdate(ObjectHandle component) const noexcept override;
    Span<const DeferredKinematicUpdate> TakeDeferredKinematicUpdates() noexcept override;
    void SetBodyNotifyContacts(PhysicsBodyHandle body, bool notify) noexcept override;
    void SetBodyMaterial(PhysicsBodyHandle body, ObjectHandle part,
                         const BodyMaterial& material) noexcept override;
    void SetBodyTriangleMaterials(PhysicsBodyHandle body, ObjectHandle part,
                                  Span<const BodyMaterial> materials) noexcept override;
    void
    SetBodyTriangleMasks(PhysicsBodyHandle body, ObjectHandle part,
                         Span<const SharedPtr<const TriangleMaterialMask>> masks) noexcept override;
    // 대상 body 질의다(JoltPhysicsSceneBodyQueries.cpp — 11.2절 PH12a).
    Result<bool> ComputePenetration(PhysicsBodyHandle body, ObjectHandle part,
                                    const CollisionShape& shape, const Vec3d& position,
                                    const Quatd& rotation, MtdResult& out) const noexcept override;
    Result<bool> TraceAgainstBody(PhysicsBodyHandle body, ObjectHandle part, const Vec3d& start,
                                  const Vec3d& end, const Quatd& rotation,
                                  const CollisionShape& shape, const QueryParams& params,
                                  HitResult& out) const noexcept override;
    Result<bool> DistanceToBody(PhysicsBodyHandle body, ObjectHandle part, const Vec3d& point,
                                BodyPointDistance& out) const noexcept override;
    Result<bool> OverlapBodyWithBody(PhysicsBodyHandle placed, ObjectHandle placedPart,
                                     const Vec3d& location, const Quatd& rotation,
                                     PhysicsBodyHandle target,
                                     ObjectHandle targetPart) const noexcept override;
    Result<BodyKinematics> ReadKinematics(PhysicsBodyHandle body) const noexcept override;
    void ApplyBodyForce(PhysicsBodyHandle body, const BodyForce& force) noexcept override;
    void SetBodyLinearVelocity(PhysicsBodyHandle body, const Vec3d& velocity,
                               bool addToCurrent) noexcept override;
    void SetBodyAngularVelocity(PhysicsBodyHandle body, const Vec3d& velocityRadians,
                                bool addToCurrent) noexcept override;
    void UpdateBodySettings(PhysicsBodyHandle body, const BodySettings& settings,
                            BodySettingsChange change) noexcept override;
    void SetBodyAwake(PhysicsBodyHandle body, bool awake) noexcept override;
    Result<void> SetBodyPhysicsDisabled(PhysicsBodyHandle body, bool disabled) noexcept override;
    Result<bool> IsBodyPhysicsDisabled(PhysicsBodyHandle body) const noexcept override;
    double DefaultMaxAngularVelocityDegrees() const noexcept override {
        return maxAngularVelocityDegrees_;
    }
    double DefaultGravityZ() const noexcept override {
        return defaultGravityZ_;
    }
    void SetGravityZ(double gravityZ) noexcept override;
    double GravityZ() const noexcept override {
        return gravityZ_;
    }
    float MaxPhysicsDeltaTime() const noexcept override {
        return maxPhysicsDeltaTime_;
    }
    Result<bool> TraceLine(const Vec3d& start, const Vec3d& end, const QueryFilter& filter,
                           const QueryParams& params, TraceMode mode, HitResult* first,
                           Array<HitResult>* all) const noexcept override;
    Result<Vec2> FindHitUv(const HitResult& hit, uint32 uvChannel) const noexcept override;
    Result<bool> TraceShape(const Vec3d& start, const Vec3d& end, const Quatd& rotation,
                            const CollisionShape& shape, const QueryFilter& filter,
                            const QueryParams& params, TraceMode mode, HitResult* first,
                            Array<HitResult>* all) const noexcept override;
    Result<bool> OverlapShape(const Vec3d& position, const Quatd& rotation,
                              const CollisionShape& shape, const QueryFilter& filter,
                              const QueryParams& params, OverlapMode mode,
                              Array<OverlapResult>* all) const noexcept override;
    Result<bool> TraceBody(PhysicsBodyHandle body, const Vec3d& start, const Vec3d& end,
                           const Quatd& rotation, const QueryFilter& filter,
                           const QueryParams& params,
                           Array<HitResult>& all) const noexcept override;
    Result<bool> OverlapBody(PhysicsBodyHandle body, ObjectHandle part, const Vec3d& position,
                             const Quatd& rotation, const QueryFilter& filter,
                             const QueryParams& params,
                             Array<OverlapResult>& all) const noexcept override;

    // 프레임의 고정 스텝이 끝났다(PhysicsResults — 7.1.17절): 프레임 힘을 지운다.
    void EndFrame() noexcept;

    // 한 step(seconds초, collision step 1)을 진행한다. remainingFrameSteps는 이 step을 포함해 이번
    // 프레임에 남은 고정 스텝 수다(PMD34 — Kinematic 목표까지 남은 이동의 1/remaining을 이 step에
    // 준다, 1이면 목표에 닿는다 — 3.3절). 0은 1로 본다. 오류: seconds가 양의 유한값이 아님
    // (InvalidArgument), Jolt 용량 초과(CapacityExceeded — step은 진행했고 경고 로그를 남긴다).
    Result<void> Step(float seconds, uint32 remainingFrameSteps = 1) noexcept;

    // end physics 콜백에 등록한 컴포넌트다(등록 순서 — PhysicsResults가 복사해 돈다).
    Span<const ObjectHandle> EndPhysicsComponents() const noexcept {
        return endPhysics_.View();
    }

    JPH::PhysicsSystem& System() noexcept {
        return system_;
    }

    TaskJobSystem& Jobs() noexcept {
        return jobs_;
    }

    // 이 장면이 step하는지다(Game·Tryout — PhysicsWorldSubsystem이 정한다). step하지 않는 장면의
    // Kinematic 이동은 언제나 teleport다(PMD16).
    void SetSimulates(bool simulates) noexcept {
        simulates_ = simulates;
    }

    // 지난 꺼냄 뒤 step에서 움직였거나 잠든 Dynamic body를 칸 번호 순으로 꺼낸다(3.4절 —
    // PhysicsResults가 부른다). 돌려준 Span은 다음 호출까지 유효하다. 오류: 할당 실패(목록을 그대로
    // 두어 다음 호출이 다시 꺼낸다).
    Result<Span<const MovedBody>> TakeMovedBodies() noexcept;

    // 지난 꺼냄 뒤 쌓인 깨움·잠듦 이벤트(Dynamic body마다 마지막 전이 하나)를 칸 번호 순으로
    // 꺼낸다(7.1.19절 — PhysicsResults가 결과 반영 뒤 부른다). 돌려준 Span은 다음 호출까지
    // 유효하다. 할당 실패면 빈 Span이고 이벤트는 칸에 남아 다음 호출이 꺼낸다.
    Span<const WakeEvent> TakeWakeEvents() noexcept;

    // 지난 꺼냄 뒤 step들이 쌓은 시뮬레이션 접촉 hit를 스텝 순서대로 꺼낸다(7.1.12절 —
    // PhysicsResults가 부른다). 돌려준 Span은 다음 호출까지 유효하다(발행 중 hook이 장면을 바꿔도
    // 그대로다).
    Span<const PhysicsContactHit> TakeContactHits() noexcept;

    // 지난 꺼냄 뒤 step들이 쌓은 접촉 쌍 시작·끝을 스텝 순서대로(스텝 안은 끝 → 시작, 각각 쌍 키
    // 순) 꺼낸다(5.4.1절 PH10 — PhysicsResults가 깨움 이벤트 뒤·hit 앞에 부른다). 돌려준 Span은
    // 다음 호출까지 유효하다.
    Span<const PhysicsContactChange> TakeContactChanges() noexcept;

    // 지난 꺼냄 뒤 step들이 끊은 constraint 통지를 스텝 순서·칸 번호 순으로 꺼낸다(8.5절 —
    // PhysicsResults가 자세 반영 전에 부른다). 돌려준 Span은 다음 호출까지 유효하다(통지 안에서
    // 장면을 바꿔도 그대로다). 부르기 전에 constraint 세대를 다시 보아야 한다(앞 통지가 지웠을 수
    // 있다).
    Span<const ConstraintBrokenNotice> TakeBrokenConstraints() noexcept;

    // constraint handle이 아직 살아 있는지다(지워졌거나 칸이 재사용되면 거짓).
    bool HasConstraint(PhysicsConstraintHandle constraint) const noexcept {
        return FindConstraint(constraint) != nullptr;
    }

    // step 전에 게임 thread의 FP 환경을 결정적 환경으로 바꿔야 했던 횟수다(누적 — 진단).
    uint64 FloatingPointCorrections() const noexcept {
        return floatingPointCorrections_;
    }

    // UniquePtr::TryMake가 부르는 생성자다(Create만 쓴다).
    JoltPhysicsScene(Allocator& allocator, JoltRuntimeLease&& runtime,
                     const PhysicsSettings& settings, WorkerScheduler* scheduler) noexcept;

private:
    // body 부분이다(7.1.22절 — 0 = 루트 자신, 그 뒤 weld한 자식 — ShapePart).
    using BodyPart = ShapePart;

    // 형상을 다시 만드는 까닭이다: 형상 값·scale 변경(UE UpdateBodyScale — 깨우고, 질량은
    // updateMassWhenScaleChanges일 때)과 weld·unweld(UE Weld·UnWeld → PostShapeChange — 깨우지
    // 않고 질량을 늘 다시 계산).
    enum class ShapeChange : uint8 {
        Resize,
        Weld,
        // 운동이 Dynamic과 그 밖 사이에서 바뀌어 운동 규칙 원소의 역할이 바뀜(7.1.29절 PH6d1b —
        // 깨우지 않고 질량을 늘 다시 계산, 진단은 운동 전환이 남긴다).
        Motion,
        // 부분 물리 재질이 바뀜(7.1.31절 PH7a1 — 밀도, 깨우지 않고 질량을 늘 다시 계산, 진단
        // 없음).
        Material,
        // 질량에 들지 않는 표면 값만 바뀜: deformable 원소의 정점(9.9.1절 PH9e2b1 — UE
        // UpdateTriMeshVertices)과 heightfield 표본(12.4절 PH13c — UE EditHeights). 깨우지 않고
        // 질량·질량 중심을 다시 계산하지 않고 자유도 구속·constraint frame을 다시 잡지 않으며 진단
        // 없음.
        Deform
    };

    // body 칸이다. 세대 0은 쓰지 않는다(PhysicsBodyHandle의 "없음").
    struct BodySlot {
        explicit BodySlot(Allocator& allocator) noexcept
            : geometry(allocator), elementShapes(allocator), parts(allocator) {
        }

        JPH::BodyID body;
        ObjectHandle component;
        // 컴포넌트의 소유 Actor다(질의 hit·무시 목록 — 7.1.7절).
        ObjectHandle actor;
        uint32 generation = 1;
        BodyMotion motion = BodyMotion::Static;
        bool live = false;
        // SetBodyPhysicsDisabled로 껐는지다(9.9.5절 PH9e6a — 참이면 broadphase 밖이라 Jolt
        // ActivateBody를 부르면 안 된다).
        bool physicsDisabled = false;
        // 응답 묶음 표 색인이다(object 층 bit 11–31 — 7.1.6절).
        uint32 responseSet = 0;
        // 형상을 다시 만들 때 쓰는 값이다(7.1.5절): scale 전 형상 원소, 지금 형상에 구운 월드
        // scale, 형상 교체 때 질량을 다시 계산할지(BodySettings::updateMassWhenScaleChanges).
        Array<BodyShapeElement> geometry;
        Vec3d scale = Vec3d::One();
        // 원소 묶음(질량 중심 감싸기 전 — 질량 변경이 감싸기만 바꾼다)과 원소 잎 형상(컴포넌트
        // sweep이 원소마다 쓴다 — 7.1.21절)이다.
        JPH::RefConst<JPH::Shape> inner;
        Array<ElementShape> elementShapes;
        // 부분 표(7.1.22절)다: geometry는 부분 순서로 이은 원소, parts[0]은 루트 자신이다.
        Array<BodyPart> parts;
        bool updateMassOnShapeChange = true;
        // 루트 deformable 원소의 처음 원천이다(정점 교체 뒤에도 남는다 — SetBodyGeometry가 같은
        // 원천을 다시 넣는지 판정, 9.9.1절 PH9e2b1). 없으면 null이다.
        SharedPtr<TriangleMeshData> deformableOrigin;
        // 질량 계산 입력이다(형상을 바꿀 때 UE 질량 규칙으로 다시 계산 — 7.1.15절).
        BodyMassValues mass;
        // 지금 질량 속성이다(운동 종류 전환 때 자유도와 함께 다시 넣는다 — 7.1.16절).
        JPH::MassProperties massProperties;
        // 형상 질량 중심을 inner에서 옮긴 양(Jolt m — 0이면 감싸기 없음, 7.1.22절)이다.
        JPH::Vec3 massShift = JPH::Vec3::sZero();
        // 자유도 잠금(7.1.16절)이다: Dynamic일 때 쓰는 허용 자유도와 CustomPlane 구속(Dynamic일
        // 때만 걸려 있다).
        DofLock dof;
        JPH::Ref<JPH::Constraint> dofConstraint;
        // 결과 목록에 이미 있는지다(중복 방지).
        bool pendingResult = false;
        // 발행할 깨움·잠듦 이벤트다(7.1.19절 — 0 없음, 마지막 전이). queuedWakeEvent면
        // wakeEventBodies_에 있다.
        WakeTransition wakeEvent = WakeTransition::None;
        bool queuedWakeEvent = false;
        // 시뮬레이션 접촉 hit를 모으는지다(BodySettings::notifyRigidBodyCollision — 7.1.12절).
        // step 동안 접촉 listener가 worker에서 읽는다(쓰기는 step 밖).
        bool notifyContacts = false;
        // hit 문턱(7.1.12절)이 쓰는 step 시작 선속도(Update 전 — 중력 적분 전, UE PreV)와 그
        // 값을 찍은 step 표지(steps_ + 1 — 다르면 step 시작에 잠들어 있어 0이다)다.
        JPH::Vec3 stepStartVelocity = JPH::Vec3::sZero();
        uint64 stepStartStamp = 0;
        // kinematicTargets_에 이미 있는지다(중복 방지 — hasTarget과 따로: teleport가 목표를 지워도
        // 목록에는 남는다).
        bool queuedTarget = false;
        // 목표를 프레임의 남은 고정 스텝에 나누는지다(고정 스텝 루프 밖에서 준 목표 — PMD34).
        bool targetSplits = true;
        // 다음 step에 더할 충격량 몫(7.1.17절 — Jolt 단위 속도 변화)이다. queuedImpulse면
        // pendingImpulses_에 있다(거짓이면 목록에 남은 칸이라도 건너뛴다).
        bool queuedImpulse = false;
        JPH::Vec3 pendingLinearVelocity = JPH::Vec3::sZero();
        JPH::Vec3 pendingAngularVelocity = JPH::Vec3::sZero();
        // 이번 프레임의 고정 스텝마다 줄 힘·토크다(7.1.17절 — EndFrame이 지운다).
        // queuedFrameForce면 frameForces_에 있다.
        bool queuedFrameForce = false;
        JPH::Vec3 frameForce = JPH::Vec3::sZero();
        JPH::Vec3 frameTorque = JPH::Vec3::sZero();
        // Kinematic 대기 목표(3.3절)다: hasTarget이면 다음 step 직전에
        // startPosition·startRotation으로 되돌린 뒤 targetPosition·targetRotation으로
        // MoveKinematic한다.
        bool hasTarget = false;
        // 지난 step에 MoveKinematic했는지다(목표 없는 다음 step에서 속도를 0으로 둔다).
        bool movedLastStep = false;
        JPH::RVec3 startPosition = JPH::RVec3::sZero();
        JPH::Quat startRotation = JPH::Quat::sIdentity();
        JPH::RVec3 targetPosition = JPH::RVec3::sZero();
        JPH::Quat targetRotation = JPH::Quat::sIdentity();
        // 이 body를 쓰는 붙은 constraint 수와 충돌 끔 쌍 수다(8.3·8.4절 — 0이면 찾지 않는다).
        uint32 constraints = 0;
        uint32 ignorePairs = 0;
        // 붙은 constraint frame이 기준으로 삼은 질량 중심(Jolt body 공간 m)이다. 형상이 바뀌면
        // 차이를 Jolt NotifyShapeChanged로 알린다(8.3절).
        JPH::Vec3 constraintCenter = JPH::Vec3::sZero();
    };

    // constraint 칸이다(8.2·8.3절). 세대 0은 쓰지 않는다. child가 null이면 월드 고정 쪽은
    // parent다(만들 때 바꿔 둔다 — child는 늘 body다). joint가 null이면 쓰던 body가 지워져
    // 떨어졌다.
    struct ConstraintSlot {
        uint32 generation = 1;
        bool live = false;
        PhysicsBodyHandle child;
        PhysicsBodyHandle parent;
        Transform childFrame;
        Transform parentFrame;
        ConstraintLimits limits;
        ConstraintDrives drives;
        ConstraintBreakSettings breaking;
        bool disableCollision = false;
        // 끊김 통지 대상이다(desc 그대로 — 8.5절).
        ObjectHandle owner;
        PhysicsConstraintBrokenFn onBroken = nullptr;
        // 끊겼는지다(Jolt 구속은 꺼 두고 칸·충돌 끔은 남긴다 — 8.3절).
        bool broken = false;
        // 마지막으로 푼 step에서 구속이 자식에 준 힘(kg·cm/s²)·토크(kg·cm²/s²), 월드 축이다(8.4절 —
        // 스텝 뒤 활성 구속만 갱신한다).
        Vec3d linearForce = Vec3d::Zero();
        Vec3d angularTorque = Vec3d::Zero();
        // 이번 step에 Jolt가 푸는 구속인지다(step 시작 때 활성 — MarkSolvingConstraints).
        bool solving = false;
        // 충돌 끔 쌍을 장면 표에 넣었는지다.
        bool ignoring = false;
        // SLERP 각속도 drive가 켜졌는지다(목표가 부모 frame이라 스텝마다 자식 축으로 돌린다 —
        // 8.4절). 켜진 칸 수는 slerpVelocityConstraints_다.
        bool slerpVelocity = false;
        JPH::Ref<JPH::SixDOFConstraint> joint;
    };

    // 충돌 끔 쌍 판정이다(8.4절 — Jolt GroupFilter, group ID = body 칸 번호). broadphase 쌍마다
    // 접촉 cache 재사용 전에 불리고 step 동안 worker에서 표를 읽기만 한다(쓰기는 step 밖). 장면
    // 멤버로 박혀 있어(SetEmbedded) body가 쥐는 참조가 지우지 않는다 — PhysicsSystem보다 먼저
    // 생기고 늦게 사라진다.
    class IgnorePairFilter final : public JPH::GroupFilter {
    public:
        explicit IgnorePairFilter(const JoltPhysicsScene& scene) noexcept : scene_(scene) {
            SetEmbedded();
        }

        bool CanCollide(const JPH::CollisionGroup& first,
                        const JPH::CollisionGroup& second) const override;

    private:
        const JoltPhysicsScene& scene_;
    };

    // 잠든 body를 모은다. Jolt가 활성 목록 잠금 아래(job thread 또는 RemoveBody를 부른 게임
    // thread)에서 부르므로 할당하지 않는다: 용량은 CreateBody가 Reserve로 미리 잡고, 넘치면 센다.
    class ActivationListener final : public JPH::BodyActivationListener {
    public:
        explicit ActivationListener(Allocator& allocator) noexcept
            : deactivated_(allocator), transitionData_(allocator), transitionAwake_(allocator) {
        }

        void OnBodyActivated(const JPH::BodyID&, JPH::uint64 userData) override;

        void OnBodyDeactivated(const JPH::BodyID&, JPH::uint64 userData) override;

        // 깨움·잠듦 전이 기록을 끄거나 켠다(게임 thread, step 밖 — 이벤트를 내지 않는 Jolt 호출을
        // 감싼다, 7.1.19절). 잠듦 결과 목록 기록은 늘 한다.
        void SetRecordTransitions(bool record) noexcept;

        // 쌓인 전이(user data, 깨움 여부)를 out 끝에 옮기고 비운다(step 밖). 돌려주는 값은 용량이
        // 모자라 놓친 수다.
        uint64 TakeTransitionsInto(Array<JPH::uint64>& userData, Array<bool>& awake) noexcept;

        // 용량을 capacity 이상으로 잡는다(게임 thread, step 밖). 오류: 할당 실패.
        Result<void> Reserve(usize capacity) noexcept;

        // 쌓인 user data를 out 끝에 옮기고 비운다(step 밖). 돌려주는 값은 용량이 모자라 놓친 수다.
        uint64 TakeInto(Array<JPH::uint64>& out) noexcept;

    private:
        void RecordTransition(JPH::uint64 userData, bool awake) noexcept;

        platform::Mutex mutex_;
        Array<JPH::uint64> deactivated_;
        uint64 dropped_ = 0;
        // 깨움·잠듦 전이다(순서대로 — 용량은 deactivated_와 같이 잡는다).
        Array<JPH::uint64> transitionData_;
        Array<bool> transitionAwake_;
        uint64 droppedTransitions_ = 0;
        bool recordTransitions_ = true;
    };

    // step 안에서 모은 접촉 하나다(7.1.12절 — Jolt 순서: body 1 ID < body 2 ID). 위치는 Jolt 좌표,
    // 법선은 body 1에서 body 2 쪽, 추정 충격량은 body 2가 받는 값이다(LinearCast body가 낀 접촉만
    // 계산한다).
    struct ContactNotice {
        JPH::uint64 userData1 = 0;
        JPH::uint64 userData2 = 0;
        JPH::SubShapeID subShape1;
        JPH::SubShapeID subShape2;
        // 접촉한 원소의 부분 번호다(7.1.22절 — hit 컴포넌트).
        uint32 part1 = 0;
        uint32 part2 = 0;
        JPH::RVec3 point = JPH::RVec3::sZero();
        JPH::Vec3 normal = JPH::Vec3::sZero();
        float depth = 0.0f;
        bool probe = false;
        JPH::Vec3 estimatedImpulse = JPH::Vec3::sZero();
        // 이 하위 형상 쌍이 받은 충격량이다(body 2 기준 — step 뒤 EmitContactPair가 채운다,
        // probe면 0). 0이 아니거나 probe인 통지만 hit·접촉 쌍 시작이 된다(UE 형상 쌍마다
        // 거름 — EventDefaults.cpp:173, 5.4.1절).
        JPH::Vec3 impulse = JPH::Vec3::sZero();

        bool Pushes() const noexcept {
            return probe || impulse != JPH::Vec3::sZero();
        }
    };

    // 접촉 listener다(6.4절·7.1.12절). probe 접촉의 반작용을 끄고, 알림 표지가 있는 body가 낀
    // 접촉을 미리 잡은 배열에 복사한다. Jolt가 step 중 여러 worker에서 동시에 부르므로 할당하지
    // 않는다(용량이 모자라면 센다). 게임 코드를 부르지 않는다.
    class ContactCollector final : public JPH::ContactListener {
    public:
        ContactCollector(const JoltPhysicsScene& scene, Allocator& allocator) noexcept
            : scene_(scene), notices_(allocator) {
        }

        void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2,
                            const JPH::ContactManifold& manifold,
                            JPH::ContactSettings& settings) override;
        void OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2,
                                const JPH::ContactManifold& manifold,
                                JPH::ContactSettings& settings) override;

        // 용량을 capacity 이상으로 잡는다(게임 thread, step 밖). 오류: 할당 실패.
        Result<void> Reserve(usize capacity) noexcept;

        // 모은 접촉이다(게임 thread, step 밖에서만 읽고 비운다).
        Array<ContactNotice>& Notices() noexcept {
            return notices_;
        }

        // 지난 꺼냄 뒤 용량이 모자라 놓친 수를 돌려주고 0으로 둔다(step 밖).
        uint64 TakeDropped() noexcept;

    private:
        void Record(const JPH::Body& body1, const JPH::Body& body2,
                    const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) noexcept;

        const JoltPhysicsScene& scene_;
        platform::Mutex mutex_;
        Array<ContactNotice> notices_;
        uint64 dropped_ = 0;
    };

    const BodySlot* FindSlot(PhysicsBodyHandle body) const noexcept;

    // body user data의 칸이 살아 있고 접촉 hit를 모으는지다(listener — step 중 읽기만).
    bool WantsContacts(JPH::uint64 userData) const noexcept;

    // 질의 수집기가 모은 hit 하나다(7.1.7·7.1.8절). stops는 자르기 기준(시작 겹침이 아닌 막음 —
    // ObjectTypes All은 거짓), reportBlocking은 결과의 blockingHit이다. order는 First의 순서
    // key(Jolt early-out fraction — 시작 겹침은 −깊이)다. shape hit는 접촉점·penetration
    // axis·깊이를 더 쓴다.
    struct QueryHitRecord {
        float fraction = 0.0f;
        float order = 0.0f;
        JPH::BodyID body;
        JPH::SubShapeID subShape;
        uint32 slot = 0;
        // 맞은 원소의 부분 번호다(7.1.22절 — hit 컴포넌트, 합치기·순서 key).
        uint32 part = 0;
        bool stops = false;
        bool reportBlocking = false;
        bool initial = false;
        JPH::RVec3 contact = JPH::RVec3::sZero();
        JPH::Vec3 axis = JPH::Vec3::sZero();
        float depth = 0.0f;
        // 양면 삼각형 메시의 뒷면 ray hit다(법선을 ray 쪽으로 뒤집는다 — 7.1.29절 PH6d2).
        bool backFace = false;
        // 닿기만 한 채 시작해 축을 다시 구할 hit다(RefineStartHits).
        bool touches = false;
        // 축을 지형의 앞면 법선으로 바꿨지만 삼각형의 변으로 닿은 시작 겹침이다(RefineStartHits).
        bool edgeStart = false;
        // 모서리 접촉을 거를 때만 채운다(MarkSeamContacts): 맞은 원소의 번호, 이 hit를 대신해
        // 남는 hit의 번호(자기가 남으면 자기 — 그 body의 hit 가운데 차례), 버린 hit까지 이어 오며
        // 지나온 가장 높은 접촉(남는 면의 평면에서 잰 m), 삼각형이 자기 면으로 닿았는지, 버릴
        // hit인지다.
        uint32 element = 0;
        uint32 keptBy = 0;
        float passedHeight = 0.0f;
        bool faceContact = false;
        bool dropped = false;
    };

    // 질의에서 더 뺄 body·부분이다(컴포넌트 질의 — 7.1.9·7.1.22절). null이면 빼지 않는다.
    // sweptBody는 컴포넌트 sweep의 body로, 그 모든 부분의 Actor를 뺀다(UE "All actors pointed to by
    // shapes should be ignored").
    struct QueryExclusion {
        ObjectHandle actor;
        ObjectHandle component;
        const BodySlot* sweptBody = nullptr;
    };

    // 원소 충돌 켬 필터다(7.1.21절): 질의는 대상 잎의 질의 켬, 시뮬레이션은 두 잎의 실효
    // 시뮬레이션(body 값과 교집합)을 본다. 잎이 아닌 형상(user data 표지 없음)은 통과다. 질의
    // 필터는 부분이 둘 이상인 body의 무시 목록·제외를 부분마다 본다(7.1.22절 — Jolt mBodyID2).
    class ElementQueryFilter final : public JPH::ShapeFilter {
    public:
        // layerFilter는 부분 층의 채널·응답 판정이다(compound body — 7.1.24절).
        ElementQueryFilter(const JoltPhysicsScene& scene, const QueryParams& params,
                           const QueryExclusion& exclusion,
                           const JPH::ObjectLayerFilter& layerFilter) noexcept
            : scene_(scene), params_(params), exclusion_(exclusion), layerFilter_(layerFilter) {
        }

        bool ShouldCollide(const JPH::Shape* shape2, const JPH::SubShapeID&) const override;
        bool ShouldCollide(const JPH::Shape*, const JPH::SubShapeID&, const JPH::Shape* shape2,
                           const JPH::SubShapeID&) const override;

    private:
        const JoltPhysicsScene& scene_;
        const QueryParams& params_;
        const QueryExclusion& exclusion_;
        const JPH::ObjectLayerFilter& layerFilter_;
    };

    class ElementSimFilter final : public JPH::SimShapeFilter {
    public:
        explicit ElementSimFilter(const JoltPhysicsScene& scene) noexcept : scene_(scene) {
        }

        bool ShouldCollide(const JPH::Body& body1, const JPH::Shape* shape1, const JPH::SubShapeID&,
                           const JPH::Body& body2, const JPH::Shape* shape2,
                           const JPH::SubShapeID&) const override;

    private:
        const JoltPhysicsScene& scene_;
    };

    // body 하위 형상(잎)의 부분 층이다(compound body면 칸의 parts[part].layer, 아니면 body 층 —
    // 7.1.24절). step 중 worker가 읽는다(칸 쓰기는 step 밖).
    JPH::ObjectLayer PartLayer(const JPH::Body& body, uint32 part) const noexcept;
    // 질의 hit의 판정 층이다(compound body면 잎 부분 층).
    JPH::ObjectLayer HitLayer(const JPH::BodyID& body, const JPH::SubShapeID& subShape,
                              JPH::ObjectLayer bodyLayer) const noexcept;
    // 원소 잎의 실효 충돌 켬이다(부분 층 참여 ∩ 원소 값 — 7.1.21·7.1.24절). 잎이 아니면 거짓이다.
    bool ElementEffective(const JPH::Body& body, JPH::uint64 shapeUserData,
                          CollisionEnabled& effective) const noexcept;
    // 접촉한 원소의 실효 값이 probe인지다.
    bool IsProbeElement(const JPH::Body& body, const JPH::SubShapeID& subShape) const noexcept;

    // 접촉 하위 형상의 부분 물리 재질이다(7.1.31절 PH7a1 — 원소 표지의 부분, 표지가 없으면 루트).
    // 우리 body가 아니면 null이다. 접촉 listener(job 스레드)가 step 동안 읽는다 — 부분 표는 step
    // 밖에서만 바뀐다.
    // 삼각형 슬롯별 재질 표를 만든다(비면 null). 오류: 값 하나라도 범위 밖(InvalidArgument — 부르는
    // 쪽이 Warning), 할당 실패.
    Result<SharedPtr<const TriangleMaterialTable>>
    MakeTriangleMaterials(Span<const BodyMaterial> materials) const noexcept;

    // 슬롯별 마스크 표를 만든다(비면 null — 14.8절). 오류: 할당 실패.
    Result<SharedPtr<const TriangleMaskTable>>
    MakeTriangleMasks(Span<const SharedPtr<const TriangleMaterialMask>> masks) const noexcept;

    // 부분 part에서 root 형상의 하위 형상 subShape가 쓰는 재질이다(삼각형이면 슬롯 재질, 아니면
    // 부분 재질 — 7.1.32절 PH7b2).
    static const BodyMaterial& PartMaterialAt(const BodyPart& part, const JPH::Shape& root,
                                              const JPH::SubShapeID& subShape) noexcept;

    // subShape가 맞은 삼각형 메시 원소의 UV와 그 원소 안의 삼각형 번호다. 원소에 UV가 없거나
    // 번호가 UV의 범위 밖이면 null이다.
    static const TriangleUvData* HitTriangleUvs(const BodySlot& slot, const JPH::Shape& root,
                                                const JPH::SubShapeID& subShape,
                                                uint32& triangle) noexcept;

    // 월드 point(cm)의 맞은 삼각형 안 자리다(세 모서리의 비율, 합 1). 맞은 형상이 삼각형 메시가
    // 아니거나 삼각형에 넓이가 없으면 거짓이다.
    static bool HitTriangleWeights(const JPH::Body& body, const JPH::SubShapeID& subShape,
                                   const Vec3d& point, Vec3d& weights) noexcept;

    // 월드 point(cm)에서 맞은 삼각형의 마스크가 고른 재질이다(14.8절 2). 부분에 마스크 표가 없거나,
    // 맞은 슬롯에 마스크가 없거나, 원소에 UV가 없거나, 색 칸이 비면 null이다(삼각형의 재질을 쓴다).
    static const BodyMaterial* MaskMaterialAt(const BodySlot& slot, const BodyPart& part,
                                              const JPH::Body& body,
                                              const JPH::SubShapeID& subShape,
                                              const Vec3d& point) noexcept;

    // 질의가 고른 값을 hit에 더 채운다: 맞은 표면의 물리 재질·표면 종류(returnPhysicalMaterial —
    // 7.1.32절 PH7b3)와 삼각형 번호·삼각형 안 자리(returnFaceIndex — 4.5·14.11절).
    void FillHitDetails(const QueryHitRecord& record, const QueryParams& params,
                        HitResult& hit) const noexcept;

    const BodyMaterial* ContactMaterial(const JPH::Body& body,
                                        const JPH::SubShapeID& subShape) const noexcept;

    // 두 접촉 재질로 UE 결합을 계산해 settings에 넣는다(UE PBDCollisionConstraints — 결합 방식은 두
    // 값의 큰 것, 기본 재질은 장면 결합 설정). 한쪽만 재질이면 그 값이다.
    void CombineContactMaterials(const BodyMaterial* first, const BodyMaterial* second,
                                 JPH::ContactSettings& settings) const noexcept;
    // 원소가 시뮬레이션 접촉을 만드는지다(UE bEnableSim |= bEnableProbe). 잎이 아니면 참이다.
    bool ElementSimulates(const JPH::Body& body, const JPH::Shape* shape) const noexcept;
    // 부분 층·body 층(부분이 둘 이상이면 compound)·알림 표지 합을 다시 만든다(7.1.24절).
    void RefreshPartLayers(BodySlot& slot) noexcept;

    // 질의 Jolt 필터·수집기다(JoltPhysicsSceneQueries.cpp — 칸을 읽는다).
    class QueryBodyFilter;
    class RayHitCollector;
    template <class CollectorBase>
    class ShapeHitCollector;
    class OverlapCollector;
    class TouchCollector;
    class SeamCollector;

    // Jolt 형상(Jolt 좌표·scale이 구워진 형상)으로 하는 shape trace다(TraceShape·TraceBody의 공통
    // 경로 — 7.1.8절). queryKind는 impactNormal 규칙에 쓴다. rotation은 단위 quaternion이다.
    // local은 시작 자세 기준 형상 자리(Jolt 단위 — 컴포넌트 sweep의 원소, 7.1.21절)다. 결과 위치는
    // start 기준이다(UE GeomSweepMulti가 원소 transform을 형상 안에 둔다).
    Result<bool> TraceJoltShape(const JPH::Shape& shape, CollisionShapeKind queryKind,
                                const Vec3d& start, const Vec3d& end, const Quatd& rotation,
                                const QueryFilter& filter, const QueryParams& params,
                                TraceMode mode, HitResult* first, Array<HitResult>* all,
                                const QueryExclusion& exclusion,
                                const JPH::Mat44& local = JPH::Mat44::sIdentity()) const noexcept;

    // hit 잎 형상의 원소 번호다(7.1.21절 — 표지가 없으면 0).
    int32 HitElementIndex(const QueryHitRecord& record) const noexcept;

    // body의 하위 형상이 속한 부분 번호다(7.1.22절 — 표지가 없으면 0). 질의 수집기가 부른다(잠금
    // 없는 body 인터페이스).
    uint32 PartOfHit(const JPH::BodyID& body, const JPH::SubShapeID& subShape) const noexcept;

    // 칸의 부분이다(번호가 범위 밖이면 루트 — 0).
    static const BodyPart& PartOf(const BodySlot& slot, uint32 part) noexcept;

    // 질의 인자 part(null이면 루트 자신, 아니면 weld한 자식 컴포넌트)의 부분 번호다(7.1.22절·
    // 11.2.2절). 그 컴포넌트가 부분에 없으면 IndexNone이다.
    static usize QueryPartIndex(const BodySlot& slot, ObjectHandle part) noexcept;

    // 부분이 질의 무시 목록·제외에 걸리는지다(7.1.22절).
    bool IsExcludedPart(const BodyPart& part, const QueryParams& params,
                        const QueryExclusion& exclusion) const noexcept;

    // overlap 하나를 모은다(All이면 queryHits_에 더한다 — 비우지 않는다). local은 position·rotation
    // 기준 형상 자리(Jolt 단위)다. 오류: 할당 실패.
    Result<bool> CollectOverlap(const JPH::Shape& shape, const Vec3d& position,
                                const Quatd& rotation, const JPH::Mat44& local,
                                const QueryFilter& filter, const QueryParams& params,
                                OverlapMode mode, const QueryExclusion& exclusion) const noexcept;

    // All overlap이 모은 queryHits_를 (칸, 부분)마다 합쳐 all 끝에 덧붙이고 비운다. perBody가
    // 거짓이면 번호 body를 (컴포넌트, item)마다 하나로 합친다(QueryParams::overlapPerBody).
    // 반환 값은 막는 겹침이 있는지다. 오류: all 할당 실패.
    Result<bool> FlushOverlaps(Array<OverlapResult>& all, bool perBody) const noexcept;

    // Jolt 형상으로 하는 overlap이다(OverlapShape·OverlapBody의 공통 경로 — 7.1.9절).
    Result<bool> OverlapJoltShape(const JPH::Shape& shape, const Vec3d& position,
                                  const Quatd& rotation, const QueryFilter& filter,
                                  const QueryParams& params, OverlapMode mode,
                                  Array<OverlapResult>* all,
                                  const QueryExclusion& exclusion) const noexcept;

    // 모은 hit 하나를 HitResult로 바꾼다(UE ConvertQueryImpactHit — line, shape는 시작 겹침의
    // ConvertOverlappedShapeToImpactHit 포함). shape hit는 맞은 면을 골라 record.subShape를 그
    // 면으로 바꾼다(4.5.1절 — 뒤이은 FillHitDetails가 고른 삼각형의 번호·재질을 채운다).
    // params에서는 그 값들이 필요한지만 본다. shape의 시작 hit는 RefineStartHits를 먼저 거친
    // 것이다.
    HitResult MakeLineHit(const Vec3d& start, const Vec3d& end,
                          const QueryHitRecord& record) const noexcept;
    HitResult MakeShapeHit(const Vec3d& start, const Vec3d& end, const SweptShape& swept,
                           const QueryParams& params, QueryHitRecord& record) const noexcept;

    // 시작한 자리에서 닿은 hit의 축을 바로잡는다(4.5.2·4.5.3절). 닿기만 한 것은 축과 깊이를 다시
    // 구하고, 시작 겹침은 지형이거나 중심이 평면 위면 앞면 쪽으로 민다. 다른 hit는 그대로다.
    // hits는 target(그 body의 형상)의 것이고 하위 형상 ID 순이다.
    void RefineStartHits(const SweptShape& swept, const Vec3d& delta,
                         const JPH::TransformedShape& target,
                         Span<QueryHitRecord> hits) const noexcept;
    // hit 하나를 바로잡는다.
    void RefineStartHit(const SweptShape& swept, const Vec3d& delta,
                        QueryHitRecord& record) const noexcept;

    // body의 형상과 자세를 잠금 안에서 복사한다. body가 없으면 거짓이다.
    bool CopyTarget(const JPH::BodyID& body, JPH::TransformedShape& target) const noexcept;

    // 한 body의 hits에서, 먼저 닿은 이웃 삼각형이 접촉점에서 그대로 이어지는 모서리 접촉에
    // dropped를 켠다(4.5.3절). hits는 하위 형상 ID 순이고 축을 바로잡은 것이다. 오류: 할당 실패.
    Result<void> MarkSeamContacts(const JPH::TransformedShape& target,
                                  Span<QueryHitRecord> hits) const noexcept;

    // queryHits_의 축을 바로잡고 이음매 접촉을 버린다(4.5.3절). 남은 hit는 body·하위 형상 순이다.
    // 오류: 할당 실패.
    Result<void> RefineShapeHits(const SweptShape& swept, const Vec3d& delta) const noexcept;

    // All이 모은 queryHits_를 자르고 정렬해 all 끝에 덧붙이고 비운다(4.5절). swept가 Line이면
    // line hit로 바꾼다. params가 고른 값(재질·삼각형 번호)을 채운다. 반환 값은 보고된 막는
    // hit가 있는지다. 오류: 할당 실패.
    Result<bool> FlushAllHits(const Vec3d& start, const Vec3d& end, const SweptShape& swept,
                              const QueryParams& params, Array<HitResult>& all) const noexcept;

    // 접점 쓰기가 step 밖인지 확인한다(3.2절 — step 안의 job thread가 응답 묶음 표·body를 읽는다,
    // 7.1.6절). step 안에서 부르면 Fatal이다.
    void AssertNotStepping() const noexcept;

    // 운동 종류에 맞는 자유도를 body에 넣고 CustomPlane 구속을 붙이거나 뗀다(7.1.16절 — Dynamic만).
    void ApplyDegreesOfFreedom(BodySlot& slot) noexcept;
    // 동적 body가 시뮬레이션 역할의 삼각형 메시 원소를 가지면 Warning을 남긴다(7.1.29절 — 메시는
    // 정적·Kinematic용, Jolt 메시끼리 충돌 없음). 남겼으면 참이다(CreateBodies 묶음당 한 번).
    bool WarnSimulatedTriangleMesh(const BodySlot& slot) const noexcept;
    // 동적 body가 시뮬레이션하는 원기둥 원소를 가지면 Warning 하나를 남긴다(CylinderShape 4.5절 —
    // body를 만들 때와 Dynamic으로 바꿀 때만, 크기·weld·형상 교체는 다시 알리지 않는다). 남겼으면
    // 참이다.
    bool WarnSimulatedCylinder(const BodySlot& slot) const noexcept;

    // Dynamic body에 운동 규칙 원소가 있으면(ComplexAsSimple 메시) Warning을 남긴다 — 단순 형상이
    // 삼각형 메시 대신 시뮬레이션하거나, 단순 형상이 없으면 시뮬레이션 충돌이 없다(UE PIE 경고
    // SimComplexAsSimple — 7.1.29절 PH6d1b). 남겼으면 참이다.
    bool WarnComplexAsSimpleDynamic(const BodySlot& slot) const noexcept;

    // CreateBodies 묶음 안에서 이미 남긴 desc별 Warning이다(같은 원인은 묶음당 한 번 — 13.2.2절).
    struct CreateWarnings {
        bool material = false;
        bool triangleMaterial = false;
        bool responseSet = false;
        // 이 묶음에서 마지막으로 처음 빌드한 deformable 소스다(같은 소스 desc만 조용히 — 원인이
        // 소스다).
        const TriangleMeshData* deformableSource = nullptr;
        bool cylinder = false;
        bool triangleMesh = false;
        // ComplexAsSimple 두 문구(단순 형상이 대신 시뮬레이션·시뮬레이션 충돌 없음)는 원인이 달라
        // 따로다.
        bool complexAsSimpleShapes = false;
        bool complexAsSimpleNoCollision = false;
    };

    // CreateBodies 넣기 단계의 임시 목록이다(장면이 쥐고 용량을 재사용 — 단건 CreateBody가 호출마다
    // 할당하지 않게). awakeOrder는 깨울 body의 desc 차례 사본이다(AddBodiesPrepare가 awake를
    // 섞는다).
    struct CreateScratch {
        explicit CreateScratch(Allocator& allocator) noexcept
            : indices(allocator), ids(allocator), layers(allocator), awake(allocator),
              awakeOrder(allocator), asleep(allocator) {
        }

        void Clear() noexcept {
            indices.Clear();
            ids.Clear();
            layers.Clear();
            awake.Clear();
            awakeOrder.Clear();
            asleep.Clear();
        }

        Array<uint32> indices;
        Array<JPH::BodyID> ids;
        Array<JPH::ObjectLayer> layers;
        Array<JPH::BodyID> awake;
        Array<JPH::BodyID> awakeOrder;
        Array<JPH::BodyID> asleep;
    };

    // CreateBodies 준비 단계의 body 하나다(칸을 받기 전 — 13.2.2절 1). 소멸하면 남은 형상 참조와
    // 공유 형상 키를 놓는다(칸으로 옮긴 뒤에는 비어 무동작). 응답 묶음은 CreateBodies가 놓는다.
    struct PreparedBody {
        PreparedBody(Allocator& allocator, SharedShapeCache& cache) noexcept
            : geometry(allocator), elementShapes(allocator), parts(allocator), cache(&cache) {
        }

        ~PreparedBody();
        PreparedBody(PreparedBody&&) noexcept = default;
        PreparedBody& operator=(PreparedBody&&) = delete;
        PreparedBody(const PreparedBody&) = delete;
        PreparedBody& operator=(const PreparedBody&) = delete;

        Array<BodyShapeElement> geometry;
        Array<ElementShape> elementShapes;
        Array<BodyPart> parts;
        BodyShape shape;
        BodyMass bodyMass;
        BodyMassValues mass;
        DofLock dof;
        uint32 responseSet = 0;
        bool hasResponseSet = false;
        SharedShapeCache* cache = nullptr;
    };

    // desc 하나를 CreateBody 규칙으로 검사하고 형상·부분·질량·응답 묶음을 마련한다(칸·Jolt body는
    // 건드리지 않는다). 오류: CreateBody와 같다.
    Result<void> PrepareBody(const BodyCreateDesc& desc, PreparedBody& prepared,
                             CreateWarnings& warnings) noexcept;
    // 마련한 값으로 칸 index의 Jolt body 설정을 만든다(user data는 칸 번호·세대).
    JPH::BodyCreationSettings MakeBodyCreationSettings(const BodyCreateDesc& desc,
                                                       const PreparedBody& prepared,
                                                       uint32 index) const noexcept;
    // 장면에 넣은 Jolt body created로 칸 index를 채운다(형상·부분은 prepared에서 옮긴다).
    void FillCreatedSlot(uint32 index, const BodyCreateDesc& desc, PreparedBody& prepared,
                         JPH::BodyID created, JPH::ObjectLayer layer,
                         CreateWarnings& warnings) noexcept;

    // 운동 규칙 원소(BodyElementMotionRule)가 있으면 지금 운동으로 형상을 다시 만든다(7.1.29절
    // PH6d1b). 실패하면 이전 형상을 두고 Warning BodyShapeRebuildFailed다.
    void ApplyMotionRoles(BodySlot& slot) noexcept;

    void DetachDofConstraint(BodySlot& slot) noexcept;

    // ---- constraint(8장) ----

    const ConstraintSlot* FindConstraint(PhysicsConstraintHandle constraint) const noexcept;
    // 칸 값으로 Jolt 구속을 만들어 장면에 넣는다(두 body가 살아 있어야 한다).
    void AttachJoint(ConstraintSlot& slot) noexcept;
    // 칸의 Jolt 구속이 돌아야 하는지다: 끊기지 않았고 두 body가 모두 물리 켜짐이다(9.9.5절
    // PH9e6a — UE EnableParticle은 두 particle이 켜지고 끊기지 않은 joint만 다시 켠다).
    bool JointRuns(const ConstraintSlot& slot) const noexcept;
    // body를 쓰는 붙은 Jolt 구속의 켜짐을 JointRuns로 맞춘다(물리 끔·켬 뒤). wakePartners면 구속
    // 상대 body(Static·물리 끈 body 빼고)를 깨운다(끌 때 — Chaos island 깨움).
    void SyncBodyJoints(PhysicsBodyHandle body, bool wakePartners) noexcept;
    // Jolt 구속을 장면에서 뗀다(칸 값은 둔다).
    void DetachJoint(ConstraintSlot& slot) noexcept;
    // 지울 body를 쓰는 constraint를 떼고 충돌 끔 쌍을 뺀다(8.3절 — 칸 재사용 body에 남지 않게).
    void DetachBodyConstraints(uint32 bodyIndex) noexcept;
    // 형상을 바꾼 body의 질량 중심 이동을 붙은 constraint에 알린다(8.3절).
    void SyncConstraintCenters(uint32 bodyIndex) noexcept;
    // 칸의 충돌 끔 쌍을 장면 표에 넣거나 뺀다. 오류: 할당 실패.
    Result<void> AddIgnorePair(ConstraintSlot& slot) noexcept;
    void RemoveIgnorePair(ConstraintSlot& slot) noexcept;
    bool IsIgnoredPair(uint32 first, uint32 second) const noexcept;
    // 공용 무시 표의 쌍 세기를 하나 늘리거나 줄인다(constraint 몫과 API 몫이 같이 센다 — 8.4절,
    // 9.4절). 0 → 1·1 → 0에서 두 body의 GroupFilter를 켜고 끈다.
    Result<void> AddIgnoreCount(uint32 first, uint32 second) noexcept;
    void RemoveIgnoreCount(uint32 first, uint32 second) noexcept;
    // 지울 body의 API 몫 쌍을 모두 뺀다(9.4절).
    void RemoveApiIgnorePairs(uint32 bodyIndex) noexcept;
    // body 칸의 충돌 끔 group을 켜거나 끈다.
    void SetIgnoreGroup(uint32 bodyIndex, bool enabled) noexcept;
    // 칸 한계를 Jolt 구속에 넣는다(만든 뒤 바꿀 때).
    void ApplyJointLimits(ConstraintSlot& slot) noexcept;
    // 칸 drive·목표를 Jolt motor에 넣는다(한계 뒤 — 실효 Locked 축은 끈다, 목표 자세는 한계로
    // 잘린다).
    void ApplyJointMotors(ConstraintSlot& slot) noexcept;
    // 칸의 SLERP 각속도 표지와 켜진 칸 수를 맞춘다.
    void SetSlerpVelocity(ConstraintSlot& slot, bool enabled) noexcept;
    // Update 직전에 이번 step에 풀 구속을 표시한다(Jolt는 step 시작 때 활성 구속만 푼다 —
    // ConstraintManager::GetActiveConstraints). kinematic 목표가 깨운 body까지 본 뒤에 부른다.
    void MarkSolvingConstraints() noexcept;
    // 고정 스텝 뒤 이번 step에 푼 구속의 힘·토크를 읽고 끊김 문턱을 본다(8.4절 — 넘으면 끊고
    // 통지를 쌓는다).
    void CollectConstraintForces(float seconds) noexcept;
    // SLERP 각속도 목표(부모 frame)를 지금 상대 자세로 자식 축에 돌려 넣는다(고정 스텝마다
    // Update 전 — 8.4절).
    void UpdateSlerpVelocityTargets() noexcept;

    // 루트 형상 값·scale로 형상을 다시 만들어 바꾸고 깨운다(7.1.5절 — weld 부분은 그대로 둔다).
    // 실패하면 이전 형상을 둔다. geometry가 slot.geometry 자신이어도 된다. deformableReport는
    // deformable 원소 다시 만들기의 진단이다(새 원천이면 Warn — 9.9.1절 PH9e2b1). 오류: 형상 없음·
    // 비유한 값(InvalidArgument), 할당 실패.
    Result<void> ReplaceShape(BodySlot& slot, Span<const BodyShapeElement> geometry,
                              const Vec3d& scale, TriangleMeshReport deformableReport) noexcept;

    // 원소 값·부분 표·scale로 형상을 만들어 칸에 넣는다(성공해야 바꾼다 — 7.1.22절). change가
    // 깨움·질량 규칙을 고른다. deformableReport는 deformable 원소의 진단이다(처음 보는 원천만
    // Warn, 나머지는 Quiet — 9.9.1절 PH9e2b1). 오류: MakeBodyShape와 같다.
    Result<void>
    ApplyShape(BodySlot& slot, Array<BodyShapeElement>&& values, Array<BodyPart>&& parts,
               const Vec3d& scale, ShapeChange change,
               TriangleMeshReport deformableReport = TriangleMeshReport::Quiet) noexcept;

    // 칸의 부분 표에서 skip 부분을 뺀 원소 값·부분 표 사본을 values·parts 끝에 만든다(범위를 다시
    // 매긴다). replaceRoot가 null이 아니면 루트 원소를 그것으로 바꾼다. 오류: 할당 실패.
    Result<void> CopyParts(const BodySlot& slot, usize skip,
                           const Span<const BodyShapeElement>* replaceRoot,
                           Array<BodyShapeElement>& values, Array<BodyPart>& parts) const noexcept;

    // body user data(칸 번호·세대)의 칸을 결과 목록에 한 번만 넣는다(살아 있는 Dynamic만).
    void MarkMoved(JPH::uint64 userData) noexcept;

    // step 직전 Kinematic 목표 적용과 목표 없는 Kinematic 정지(3.3절)다. 목표까지 남은 이동의
    // 1/remainingFrameSteps를 이 step에 준다(PMD34).
    void ApplyKinematicTargets(float seconds, uint32 remainingFrameSteps) noexcept;

    // 충격량 몫(Jolt 속도 변화)을 칸에 쌓아 다음 step에 더하게 한다(7.1.17절). 대기 목록에 넣지
    // 못하면 그 자리에서 더한다(할당 실패 한정). motion은 body 잠금 아래의 운동 속성이다.
    void QueueImpulse(uint32 index, JPH::MotionProperties& motion, JPH::Vec3Arg linear,
                      JPH::Vec3Arg angular) noexcept;
    // 힘·토크(Jolt 단위)를 다음 step 한 번(Jolt 누적 힘) 또는 이번 프레임의 고정 스텝마다(프레임
    // 힘) 준다(7.1.17절). body는 잠금 아래다.
    void AddStepForce(uint32 index, JPH::Body& body, JPH::Vec3Arg force, JPH::Vec3Arg torque,
                      bool everyFixedStep) noexcept;
    // 새 질량 입력 mass로 질량 속성을 다시 넣는다(7.1.18절 — 깨우지 않는다). 질량 중심 이동이
    // 바뀐 때만 형상(원소 묶음의 감싸기)을 바꾼다(UE UpdateMassProperties는 형상을 건드리지
    // 않는다 — 접촉 cache를 지키려고).
    void RebuildMass(BodySlot& slot, const BodyMassValues& mass) noexcept;
    // 형상에서 빼지 못한 weld 부분을 끈다(7.1.22절). 장면의 allocator를 쓰지 않는다.
    void DetachPart(BodySlot& slot, usize index) noexcept;
    // 칸의 자유도와 gyroscopic 표지(gyroscopicTorque && 회전 bit 잠금 없음)를 body에 넣는다.
    void ApplyGyroscopic(BodySlot& slot, bool requested) noexcept;
    // 쌓인 전이 기록을 칸의 깨움·잠듦 이벤트로 옮긴다(7.1.19절 — 살아 있는 같은 세대의 Dynamic
    // 칸만, 마지막 전이가 이긴다).
    void CollectWakeTransitions() noexcept;
    // 이벤트를 내지 않는 Jolt 호출(call)을 전이 기록 없이 한다. clearPending이면 칸의 쌓인
    // 이벤트도 지운다(UE ClearEvents).
    template <class Call>
    void WithoutWakeEvents(BodySlot& slot, bool clearPending, Call&& call) noexcept;
    // 칸의 대기 충격량 몫·프레임 힘을 버린다(body 삭제·Kinematic 전환).
    static void DropPendingImpulse(BodySlot& slot) noexcept;
    // step 직전 대기 충격량 몫을 Dynamic body 속도에 더하고 프레임 힘을 누적 힘에 넣는다(결정적 FP
    // 환경 안 — 7.1.17절).
    void ApplyPendingImpulses() noexcept;

    // step 직후 활성·잠든 Dynamic body를 결과 목록에 더한다(3.4절).
    void CollectMovedBodies() noexcept;

    // step 직후 이번 step의 접촉을 정렬·합쳐 hit 목록에 더한다(7.1.12절).
    void CollectContactHits() noexcept;

    // 같은 body 쌍의 접촉 묶음 하나를 hit로 바꾼다(알림 표지가 있는 쪽마다 하나). 통지마다
    // 하위 형상 쌍 충격량을 채우고, 접촉 쌍 장부(5.4.1절)에 줄 컴포넌트 쌍도 모은다.
    void EmitContactPair(Span<ContactNotice> group) noexcept;

    // 받는 쪽(receiverIsFirst면 body 1) 기준으로 통지 하나의 hit 값을 채운다(7.1.12절 규칙 —
    // impulse는 body 2가 받은 쌍 충격량, probe면 0).
    void FillContactHit(const BodySlot& meSlot, const BodySlot& otherSlot, bool receiverIsFirst,
                        const ContactNotice& notice, const JPH::Vec3& impulse,
                        PhysicsContactHit& hit) noexcept;

    // 접촉 쌍 장부(JoltPhysicsSceneContactPairs.cpp — 5.4.1절 PH10)다. ContactPairEntry는 장부
    // 칸(키는 컴포넌트 handle 둘, 작은 쪽이 A — body·부분은 마지막 접촉 값, notify는 시작을 받은
    // 쪽)이고 ContactPairTouch는 이번 step 통지에서 만든 쌍(첫 통지·쌍 충격량·A가 body 1인지·시작
    // 조건·통지 순서)이다.
    struct ContactPairEntry {
        ObjectHandle componentA;
        ObjectHandle componentB;
        ObjectHandle actorA;
        ObjectHandle actorB;
        PhysicsBodyHandle bodyA;
        PhysicsBodyHandle bodyB;
        uint32 partA = 0;
        uint32 partB = 0;
        bool notifyA = false;
        bool notifyB = false;
    };

    struct ContactPairTouch {
        ContactPairEntry entry;
        const ContactNotice* notice = nullptr;
        JPH::Vec3 impulse = JPH::Vec3::sZero();
        bool aIsFirst = false;
        bool starts = false;
        usize order = 0;
    };

    // body 쌍 묶음의 통지에서 컴포넌트 쌍을 모은다(같은 컴포넌트끼리·양쪽 알림 없음은 뺀다).
    void RecordContactTouches(Span<const ContactNotice> group, const BodySlot& slot1,
                              const BodySlot& slot2, const JPH::Vec3& impulse) noexcept;
    // 이번 step 쌍과 장부를 병합해 시작·끝을 쌓는다(noticesLost면 끝 판정을 하지 않는다).
    void UpdateContactPairs(bool noticesLost) noexcept;
    // 통지가 없는 장부 칸이 끝났는지다(5.4.1절 끝 조건).
    bool ContactPairEnded(const ContactPairEntry& entry) const noexcept;
    // 부분이 그 컴포넌트로 남아 있고 접촉에 끼는지다(충돌 켬 physics·probe, body 물리 켬).
    bool PartStillTouches(const BodySlot& slot, uint32 part, ObjectHandle component) const noexcept;
    // 쌍의 끝을 고른 쪽(endA·endB)마다 쌓는다.
    void PushContactEnded(const ContactPairEntry& entry, bool endA, bool endB) noexcept;
    // 장부 칸 한 쪽의 마지막 접촉 부분이 그 컴포넌트로 남아 있고 알림 표지를 껐는지다(5.4.1절
    // 알림 표지 바꾸기 — 부분이 없으면 거짓, 끝 조건이 따로 본다).
    bool PartTurnedOffNotify(PhysicsBodyHandle body, uint32 part,
                             ObjectHandle component) const noexcept;

    // hit 문턱이 있으면 step 직전 활성 Dynamic body의 선속도를 칸에 찍는다(7.1.12절).
    void RecordStepStartVelocities() noexcept;

    // 칸 body의 이번 step 선속도 변화가 성분마다 문턱 이하인지다(Dynamic만 — 그 밖은 0).
    bool IsVelocityChangeUnderThreshold(const BodySlot& slot) const noexcept;

    // 멤버 순서가 수명 순서다: Jolt 공유 자원 참조가 가장 먼저 생기고 가장 늦게 사라진다.
    JoltRuntimeLease runtime_;
    BroadPhaseLayers broadPhaseLayers_;
    ObjectVsBroadPhaseFilter objectVsBroadPhase_;
    // 쌍 필터가 빌리므로 그보다 먼저 생기고 늦게 사라진다.
    ResponseSetTable responseSets_;
    ObjectLayerPairFilter layerPairs_;
    JPH::TempAllocatorImpl temp_;
    TaskJobSystem jobs_;
    // PhysicsSystem이 가리키므로 그보다 먼저 생기고 늦게 사라진다.
    ActivationListener activations_;
    ContactCollector contacts_;
    ElementSimFilter simShapeFilter_{*this};
    // body가 group으로 가리키므로 PhysicsSystem보다 먼저 생기고 늦게 사라진다(8.4절). 표는 (낮은
    // 칸, 높은 칸) 키의 정렬 배열과 같은 쌍 constraint 수다(step 동안 읽기만 — 이진 탐색).
    IgnorePairFilter ignoreFilter_{*this};
    Array<uint64> ignoreKeys_;
    Array<uint32> ignoreCounts_;
    // API 몫 충돌 끔 쌍(DisableBodyPairCollision — 칸 번호 쌍 키, 정렬)이다(9.4절).
    Array<uint64> apiIgnoreKeys_;
    // end physics 콜백 등록 컴포넌트(등록 순서)다(9.4절).
    Array<ObjectHandle> endPhysics_;
    // 미룬 kinematic 갱신 표시(표시 순서)와 꺼낸 표시다(9.9.6절 — 꺼낸 span은 다음 Take까지).
    Array<DeferredKinematicUpdate> deferredKinematics_;
    Array<DeferredKinematicUpdate> takenKinematics_;
    JPH::PhysicsSystem system_;
    uint64 steps_ = 0;
    uint64 floatingPointCorrections_ = 0;
    Array<BodySlot> slots_;
    Array<uint32> freeSlots_;
    // CreateBodies 준비 목록(호출 끝에 비운다)과 넣기 임시 목록이다(13.2.2절 — 용량 재사용).
    Array<PreparedBody> createPrepared_;
    CreateScratch createScratch_;
    // constraint 칸과 빈 칸 목록이다(8.2절).
    Array<ConstraintSlot> constraints_;
    Array<uint32> freeConstraints_;
    uint32 slerpVelocityConstraints_ = 0;
    // hull·삼각형 메시 안쪽 형상 공유(7.1.30절 — body 칸의 원소 형상이 키를 쥔다).
    SharedShapeCache sharedShapes_;
    // 결과 목록(handle — 칸 재사용을 세대로 거른다)·Kinematic 목표가 있는 칸·지난 step에 움직인
    // Kinematic 칸이다.
    Array<PhysicsBodyHandle> pendingResults_;
    Array<uint32> kinematicTargets_;
    Array<uint32> kinematicMoving_;
    // 깨움·잠듦 이벤트가 있는 body와 꺼낸 이벤트·전이 임시 목록이다(7.1.19절).
    Array<PhysicsBodyHandle> wakeEventBodies_;
    Array<WakeEvent> wakeEvents_;
    Array<JPH::uint64> transitionData_;
    Array<bool> transitionAwake_;
    // 대기 충격량 몫·프레임 힘이 있는 칸이다(7.1.17절).
    Array<uint32> pendingImpulses_;
    Array<uint32> frameForces_;
    // 재사용하는 임시 목록이다: step 직후 활성 body(Jolt 배열 — Jolt 할당 hook)·잠든 body user
    // data·꺼낸 결과.
    JPH::BodyIDVector activeBodies_;
    Array<JPH::uint64> slept_;
    Array<MovedBody> moved_;
    // 쌓는 접촉 hit 목록과 꺼내 준 목록이다(TakeContactHits가 두 버퍼를 바꿔 쥔다 — 용량 재사용).
    Array<PhysicsContactHit> contactHits_;
    Array<PhysicsContactHit> takenContactHits_;
    // 접촉 쌍 장부(쌍 키 순)와 병합 임시, 이번 step 쌍, 쌓는 시작·끝과 꺼내 준 목록, 이번 step
    // 시작(끝 뒤에 붙인다)이다(5.4.1절 PH10).
    Array<ContactPairEntry> contactPairs_;
    Array<ContactPairEntry> nextContactPairs_;
    Array<ContactPairTouch> contactTouches_;
    Array<PhysicsContactChange> contactChanges_;
    Array<PhysicsContactChange> takenContactChanges_;
    Array<PhysicsContactChange> contactBegins_;
    // 이번 step에 할당 실패로 모으지 못한 접촉 쌍·시작·끝 수다(step마다 Warning 한 번).
    uint64 lostContactChanges_ = 0;
    // 쌓는 끊김 통지와 꺼내 준 목록이다(TakeBrokenConstraints가 두 버퍼를 바꿔 쥔다).
    Array<ConstraintBrokenNotice> brokenNotices_;
    Array<ConstraintBrokenNotice> takenBrokenNotices_;
    // 지난 step이 모은 접촉 수(놓친 수 포함)다 — 다음 step 전 listener 용량을 정한다.
    usize lastContactNotices_ = 0;
    // 알림 표지가 켜진 살아 있는 칸 수다(listener 용량 하한 — 7.1.12절).
    usize notifyBodies_ = 0;
    // 이번 step에 할당 실패로 저장하지 못한 hit 수다(step마다 Warning 한 번).
    uint64 lostContactHits_ = 0;
    // 접촉 hit 문턱(cm/s — PhysicsSettings::minDeltaVelocityForHitEvents)이다.
    double minDeltaVelocityForHitEvents_ = 0.0;
    // body 형상·값을 정하는 장면 설정이다(7.1.15절): 상자 margin, 각속도 상한(rad/s — body가
    // 덮어쓰지 않을 때), 선속도 상한(m/s).
    BodyShapeOptions shapeOptions_;
    // 물리 설정 각속도 상한(도/s — DefaultMaxAngularVelocityDegrees가 그대로 돌려준다).
    double maxAngularVelocityDegrees_ = 0.0;
    // 물리 설정 중력 Z(cm/s²)와 적용 중인 중력 Z(Jolt에 넣은 값과 같다 — SetGravityZ)다.
    double defaultGravityZ_ = 0.0;
    double gravityZ_ = 0.0;
    // 물리 설정 최대 물리 delta(초 — MaxPhysicsDeltaTime이 그대로 돌려준다)다.
    float maxPhysicsDeltaTime_ = 0.0f;
    float maxAngularVelocityRadians_ = 0.0f;
    // 기본 재질(원천 에셋 없음)의 결합 방식이다(물리 설정 — 7.1.31절 PH7a1).
    CombineMode defaultFrictionCombine_ = CombineMode::Average;
    CombineMode defaultRestitutionCombine_ = CombineMode::Average;
    float maxLinearVelocityMeters_ = 0.0f;
    // 반발 문턱(cm/s² — 물리 설정)과 그 값을 Jolt에 넣은 step dt(초 — 0이면 아직)다.
    double restitutionThreshold_ = 0.0;
    float restitutionStepSeconds_ = 0.0f;
    // body dofMode Default의 자유도(물리 설정 — 7.1.16절)다.
    SettingsDof defaultDegreesOfFreedom_ = SettingsDof::Full3D;
    // 질의 All이 모으는 임시 목록이다(재사용 — 질의는 게임 thread에서 하나씩).
    mutable Array<QueryHitRecord> queryHits_;
    // 이음매 접촉을 거르는 차례다(MarkSeamContacts — 재사용).
    mutable Array<uint32> seamOrder_;
    bool simulates_ = false;
    // World 고정 스텝 루프 안인지다(SetFixedStepLoop — Kinematic 목표 나눔 3.3절).
    bool inFixedStepLoop_ = false;
    // Step의 Update·Kinematic 목표 적용 중이다(AssertNotStepping).
    bool stepping_ = false;
};

template <class Call>
void JoltPhysicsScene::WithoutWakeEvents(BodySlot& slot, bool clearPending, Call&& call) noexcept {
    // 앞선 전이를 먼저 칸에 옮겨 순서를 지킨다.
    CollectWakeTransitions();
    activations_.SetRecordTransitions(false);
    call();
    activations_.SetRecordTransitions(true);
    if (clearPending) {
        slot.wakeEvent = WakeTransition::None;
    }
}

} // namespace physics

} // namespace rocks
