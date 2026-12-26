#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/Component.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/MoveOptions.h>
#include <World/Physics/PhysicsVolumeTypes.h>
#include <World/Physics/RadialFalloff.h>
#include <World/Physics/TeleportMode.h>
#include <World/Physics/WorldGravity.h>

namespace rocks {

// 평면 제약 축이다(UE EPlaneConstraintAxisSetting — MovementComponent.h:43).
ROCKS_ENUM()
enum class PlaneConstraintAxis : uint8 {
    // 저장한 planeConstraintNormal을 쓴다.
    Custom,
    X,
    Y,
    Z,
    // UE 프로젝트 전역 자유도 설정이다. Rocks에는 전역 설정이 없어 제약이 없다(법선 0).
    UseGlobalPhysicsSetting
};

// 다른 SceneComponent(갱신 대상)를 움직이는 컴포넌트의 기반이다(UE UMovementComponent —
// Docs/Design/EngineRuntime 26.3절·34.2절). 이동은 모두 대상의 MoveComponent를 지난다(sweep을 끄면
// 겹침 갱신만). sweep 이동과 침투 해소(SafeMoveUpdatedComponent)는 Docs/Design/PhysicsModule
// 7.1.13절, 미끄러짐(SlideAlongSurface·TwoWallAdjust)은 34.2절이다.
//
// 규약:
// - 갱신 대상은 영속하지 않는다(UE Transient). autoRegisterUpdatedComponent면 OnRegister·OnAwake·
//   OnStart에서 소유 Actor root를 쓴다.
// - Tick은 PrePhysics다. 갱신 대상의 OnTick은 이 컴포넌트 뒤, tickBeforeOwner면 소유 Actor OnTick도
//   뒤다(그 hook을 켠 대상에만 간선을 건다).
// - 평면 제약은 constrainToPlane일 때만 적용한다.
//
// 사용 예(파생 OnTick — 벽을 따라 미끄러진다):
//   if (ShouldSkipUpdate()) { return; }
//   const Vec3d delta = Velocity() * context.deltaSeconds;
//   HitResult hit;
//   (void)SafeMoveUpdatedComponent(delta, UpdatedRotation(), true, hit, TeleportMode::None);
//   if (hit.IsValidBlockingHit()) {
//       (void)SlideAlongSurface(delta, 1.0 - hit.time, hit.normal, hit, true);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Movement", HiddenInPicker)
class ROCKS_WORLD_API MovementComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    // UE MoveComponent가 "같은 회전"으로 보는 성분 허용 오차(SCENECOMPONENT_QUAT_TOLERANCE)와
    // IsExceedingMaxSpeed의 여유 배율(1.01)이다.
    static constexpr double QuaternionTolerance = 1.0e-8;
    static constexpr double MaxSpeedSlack = 1.01;

    // 침투 해소 상수(cm — Docs/Design/PhysicsModule 7.1.13절): 밀어낼 때 더 빼는 거리(UE CVar
    // p.PenetrationPullbackDistance), 밀어낸 자리 겹침 시험의
    // 부풀림(p.PenetrationOverlapCheckInflation), 깊이가 없는 시작 겹침의 깊이(UE
    // GetPenetrationAdjustment 리터럴)다.
    static constexpr double PenetrationPullbackDistance = 0.125;
    static constexpr double PenetrationOverlapCheckInflation = 0.100;
    static constexpr double DefaultPenetrationDepth = 0.125;

    // 미끄러짐 상수(34.2절 — UE SlideAlongSurface·TwoWallAdjust 리터럴): 두 번째 미끄러짐을 하지
    // 않는 성분 크기(cm — 세 성분이 모두 이 값 이하면 0으로 본다, UE IsNearlyZero(1e-3)), 같은
    // 벽으로 보는 법선 내적 차(UE_KINDA_SMALL_NUMBER), 같은 벽에서 법선 쪽으로 미는 거리(cm)다.
    static constexpr double SlideMinDelta = 1.0e-3;
    static constexpr double SameWallTolerance = 1.0e-4;
    static constexpr double SameWallNudge = 0.01;

    explicit MovementComponent(Allocator& allocator) noexcept;

    // --- 갱신 대상 ---

    ObjectHandle UpdatedComponent() const noexcept {
        return updatedComponent_;
    }

    // 갱신 대상을 바꾼다(null은 해제 — Tick이 꺼진다, autoUpdateTickRegistration일 때). Tick 간선을
    // 옮긴다(출처 Framework). 오류: SceneComponent가 아님(TypeMismatch), 다른 World·파괴된 대상
    // (StaleHandle), 파괴 대기 대상·World 장부 밖 컴포넌트(InvalidArgument).
    virtual Result<void> SetUpdatedComponent(ObjectHandle component) noexcept;

    bool AutoRegistersUpdatedComponent() const noexcept {
        return autoRegisterUpdatedComponent_;
    }

    void SetAutoRegisterUpdatedComponent(bool autoRegister) noexcept {
        ChangeField(&MovementComponent::AssignAutoRegisterUpdatedComponent, autoRegister);
    }

    bool AutoUpdatesTickRegistration() const noexcept {
        return autoUpdateTickRegistration_;
    }

    void SetAutoUpdateTickRegistration(bool autoUpdate) noexcept {
        ChangeField(&MovementComponent::AssignAutoUpdateTickRegistration, autoUpdate);
    }

    bool TicksBeforeOwner() const noexcept {
        return tickBeforeOwner_;
    }

    void SetTickBeforeOwner(bool before) noexcept {
        ChangeField(&MovementComponent::AssignTickBeforeOwner, before);
    }

    // --- 속도 ---

    // 속도(cm/s, 월드 공간)다.
    const Vec3d& Velocity() const noexcept {
        return velocity_;
    }

    // 오류: 비유한 성분.
    Result<void> SetVelocity(const Vec3d& velocity) noexcept;

    // 갱신 대상의 ComponentVelocity를 velocity로 둔다(UE UpdateComponentVelocity). 서버가 위치를
    // 정하는 대상이면 받은 속도를 덮지 않는다.
    void UpdateComponentVelocity() noexcept;

    // velocity 0 + UpdateComponentVelocity(UE StopMovementImmediately).
    virtual void StopMovementImmediately() noexcept;

    // origin에서 radius(cm) 안이면 바깥으로 미는 힘·충격량이다(UE AddRadialForce·AddRadialImpulse —
    // Docs/Design/EngineRuntime 36.5절). 기반은 아무것도 하지 않는다(파생이 재정의한다 —
    // CharacterMovementComponent). RadialForceComponent가 갱신 대상 Primitive와 함께 부른다.
    virtual void AddRadialForce(const Vec3d& origin, double radius, double strength,
                                RadialFalloff falloff) noexcept {
        (void)origin;
        (void)radius;
        (void)strength;
        (void)falloff;
    }

    virtual void AddRadialImpulse(const Vec3d& origin, double radius, double strength,
                                  RadialFalloff falloff, bool velocityChange) noexcept {
        (void)origin;
        (void)radius;
        (void)strength;
        (void)falloff;
        (void)velocityChange;
    }

    // 최대 속도(cm/s)다(기본 0 — 파생이 재정의한다).
    virtual double MaxSpeed() const noexcept {
        return 0.0;
    }

    // |velocity|² > max(0, maxSpeed)² × MaxSpeedSlack다(UE IsExceedingMaxSpeed).
    bool IsExceedingMaxSpeed(double maxSpeed) const noexcept;

    // 중력 Z(cm/s²)다(UE GetGravityZ — 34.2절): World가 있으면 World::GravityZ(WorldSettings
    // override 또는 프로젝트 기본 — WorldSettings 3.4.3절),
    // 없으면 DefaultGravityZ. 발사체가 scale을 곱한다.
    virtual double GravityZ() const noexcept;

    // --- 물리 볼륨(Docs/Design/EngineRuntime 35.14절 — UE MovementComponent.cpp:52–90·285–305) ---

    // 갱신 대상의 물리 볼륨이다(null은 기본 볼륨 — 대상이 없어도 null).
    ObjectHandle PhysicsVolumeHandle() const noexcept;

    // 지금 물리 볼륨의 값이다(UE GetPhysicsVolume()->… — 기본 볼륨이면 기본값).
    PhysicsVolumeProperties PhysicsVolumeValues() const noexcept;

    // 물 볼륨 안인지다(UE IsInWater).
    bool IsInWater() const noexcept;

    bool AutoRegistersPhysicsVolumeUpdates() const noexcept {
        return autoRegisterPhysicsVolumeUpdates_;
    }

    // 참이면 SetUpdatedComponent가 대상의 shouldUpdatePhysicsVolume을
    // componentShouldUpdatePhysicsVolume로 둔다(UE bAutoRegisterPhysicsVolumeUpdates). 다음 대상
    // 지정부터 적용된다.
    void SetAutoRegisterPhysicsVolumeUpdates(bool autoRegister) noexcept {
        ChangeField(&MovementComponent::AssignAutoRegisterPhysicsVolumeUpdates, autoRegister);
    }

    bool ComponentShouldUpdatePhysicsVolume() const noexcept {
        return componentShouldUpdatePhysicsVolume_;
    }

    // 갱신 대상이 물리 볼륨을 추적할지다(UE bComponentShouldUpdatePhysicsVolume — 기본 거짓, 경로
    // 추종 이동(NavMovementComponent)은 참). 다음 대상 지정부터 적용된다.
    void SetComponentShouldUpdatePhysicsVolume(bool update) noexcept {
        ChangeField(&MovementComponent::AssignComponentShouldUpdatePhysicsVolume, update);
    }

    // --- 평면 제약(UE MovementComponent.cpp:417–516) ---

    bool IsConstrainedToPlane() const noexcept {
        return constrainToPlane_;
    }

    void SetConstrainToPlane(bool constrain) noexcept {
        ChangeField(&MovementComponent::AssignConstrainToPlane, constrain);
    }

    PlaneConstraintAxis PlaneConstraintAxisSetting() const noexcept {
        return planeConstraintAxis_;
    }

    // 오류: 범위 밖 enum.
    Result<void> SetPlaneConstraintAxisSetting(PlaneConstraintAxis axis) noexcept;

    // 실효 법선이다(축 설정 X·Y·Z는 그 축, Custom은 저장 값, UseGlobalPhysicsSetting은 0).
    Vec3d PlaneConstraintNormal() const noexcept;

    // 정규화해 저장하고 Custom으로 둔다(0 벡터는 0 — UE GetSafeNormal). 오류: 비유한 성분.
    Result<void> SetPlaneConstraintNormal(const Vec3d& normal) noexcept;

    // 법선 = 정규화(up × forward)(UE SetPlaneConstraintFromVectors). 오류: 비유한 성분.
    Result<void> SetPlaneConstraintFromVectors(const Vec3d& forward, const Vec3d& up) noexcept;

    const Vec3d& PlaneConstraintOrigin() const noexcept {
        return planeConstraintOrigin_;
    }

    // 오류: 비유한 성분.
    Result<void> SetPlaneConstraintOrigin(const Vec3d& origin) noexcept;

    bool SnapsToPlaneAtStart() const noexcept {
        return snapToPlaneAtStart_;
    }

    void SetSnapToPlaneAtStart(bool snap) noexcept {
        ChangeField(&MovementComponent::AssignSnapToPlaneAtStart, snap);
    }

    Vec3d ConstrainDirectionToPlane(const Vec3d& direction) const noexcept;
    Vec3d ConstrainLocationToPlane(const Vec3d& location) const noexcept;
    Vec3d ConstrainNormalToPlane(const Vec3d& normal) const noexcept;

    // 갱신 대상을 평면 위로 옮긴다(제약이 꺼져 있거나 대상이 없으면 성공 — UE
    // SnapUpdatedComponentToPlane). 오류: 대상 이동 실패.
    Result<void> SnapUpdatedComponentToPlane() noexcept;

    // --- 이동 ---

    // 갱신 대상을 delta(평면 제약 적용)만큼 옮기고 월드 회전을 rotation으로 둔다(UE
    // MoveUpdatedComponent — Docs/Design/PhysicsModule 7.1.13절). 대상이 PrimitiveComponent면
    // MoveComponent(sweep이면 막는 hit 앞에 멈춘다 — outHit), 아니면 sweep 없이 옮긴다(outHit는
    // trace 끝점만 채운 빈 hit). 반환 값은 움직였는지다(MoveComponent와 같다). 오류: 대상
    // 없음(InvalidArgument), Mobility 위반, 비유한 값.
    //
    // 사용 예:
    //   HitResult hit;
    //   (void)MoveUpdatedComponent(delta, rotation, true, &hit, TeleportMode::None);
    Result<bool> MoveUpdatedComponent(const Vec3d& delta, const Quatd& rotation, bool sweep,
                                      HitResult* outHit, TeleportMode teleport) noexcept;

    // 시작 겹침 hit를 빠져나갈 조정량이다(UE GetPenetrationAdjustment — 7.1.13절): 시작 겹침이
    // 아니면 0, 아니면 hit.normal × (깊이(없으면 DefaultPenetrationDepth) +
    // PenetrationPullbackDistance)를 평면 제약한 값이다.
    virtual Vec3d GetPenetrationAdjustment(const HitResult& hit) const noexcept;

    // 시작 겹침에서 adjustment만큼 빠져나간다(UE ResolvePenetrationImpl — 7.1.13절): 밀어낸 자리가
    // 비었으면 teleport, 아니면 sweep(그다음 두 조정량 합, 조정량 + 원래 이동, 원래 이동 순으로
    // 시도). 반환 값은 움직였는지다(조정량이 0·대상이 Primitive가 아님·소유 Actor 없음이면 거짓).
    // 오류: 이동 실패(대상 없음·Mobility 위반 등).
    virtual Result<bool> ResolvePenetration(const Vec3d& adjustment, const HitResult& hit,
                                            const Quatd& rotation) noexcept;

    // 박힌 채 시작하는 이동을 풀어 주는 sweep 이동이다(UE SafeMoveUpdatedComponent — 7.1.13절).
    // 먼저 막는 시작 겹침을 무시하지 않고 옮기고, 시작 겹침이면 ResolvePenetration 뒤 원래 이동을
    // 다시 한다. 반환 값은 마지막 이동이 움직였는지다. 대상이 없으면 outHit를 비우고(time 1)
    // 거짓이다. 오류: 이동 실패.
    //
    // 사용 예(파생 OnTick):
    //   HitResult hit;
    //   (void)SafeMoveUpdatedComponent(Velocity() * dt, UpdatedRotation(), true, hit,
    //                                  TeleportMode::None);
    virtual Result<bool> SafeMoveUpdatedComponent(const Vec3d& delta, const Quatd& rotation,
                                                  bool sweep, HitResult& outHit,
                                                  TeleportMode teleport) noexcept;

    // --- 충돌 응답(34.2절) ---

    // 막는 hit에 대한 응답 hook이다(UE HandleImpact — 기본은 아무것도 하지 않는다). timeSlice는 그
    // hit까지 쓴 시간(초), moveDelta는 시도한 이동량이다. SlideAlongSurface와 파생 Tick이 부른다.
    virtual void HandleImpact(const HitResult& hit, double timeSlice,
                              const Vec3d& moveDelta) noexcept;

    // 면을 따라 미끄러질 이동량이다(UE ComputeSlideVector): delta를 normal 평면에 투영해 time을
    // 곱한다. 평면 제약이 켜져 있으면 normal도 제약 평면에 투영한 법선을 쓴다.
    virtual Vec3d ComputeSlideVector(const Vec3d& delta, double time, const Vec3d& normal,
                                     const HitResult& hit) const noexcept;

    // 막는 hit 뒤 남은 이동을 면을 따라 미끄러진다(UE SlideAlongSurface): 첫 미끄러짐이 또 막히면
    // handleImpact일 때 HandleImpact, TwoWallAdjust로 방향을 고쳐 한 번 더 간다. 반환 값은 남은
    // 시간 중 쓴 비율 [0, 1]이다: hit가 막는 hit가 아니거나, 대상이 없거나, 미끄러짐이 원래 방향과
    // 반대이거나, 첫 이동이 오류면 0, 두 번째 이동 오류나 HandleImpact가 대상을 풀었으면 그때까지의
    // 비율이다. hit는 마지막 이동 결과로 바뀐다.
    //
    // 사용 예:
    //   (void)SlideAlongSurface(delta, 1.0 - hit.time, hit.normal, hit, true);
    virtual double SlideAlongSurface(const Vec3d& delta, double time, const Vec3d& normal,
                                     HitResult& hit, bool handleImpact) noexcept;

    // 두 면 사이에서 미끄러질 방향을 고친다(UE TwoWallAdjust): 90° 이하 모서리면 두 법선의 외적 축,
    // 아니면 새 면을 따라(원래와 반대면 0, 같은 벽이면 법선 쪽으로 SameWallNudge).
    virtual void TwoWallAdjust(Vec3d& delta, const HitResult& hit,
                               const Vec3d& oldHitNormal) const noexcept;

    // 갱신 대상의 위치를 서버가 정하는지다(SceneComponent::IsMovedByServer). 참이면 이동 함수는
    // 옮기지 않는다. 이동 함수를 거치지 않고 갱신 대상을 옮기거나 그 속도를 쓰는 파생은 먼저 이것을
    // 본다. Tick뿐 아니라 시작할 때와 조종을 넘길 때도 같다.
    bool IsUpdatedMovedByServer() const noexcept;

    // 대상이 없거나 Movable이 아니거나 서버가 위치를 정하면 참이다(UE ShouldSkipUpdate — 렌더
    // 판정은 렌더 단계).
    bool ShouldSkipUpdate() const noexcept;

protected:
    // 재생성 뒤 native handle 옮기기(ScriptRuntime 31장 32.65절 c5d2-D2 표).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    Result<void> OnRegister() noexcept override;
    // 갱신 대상의 physicsVolumeChanged 구독을 푼다.
    void OnUnregister() noexcept override;

    // 갱신 대상의 물리 볼륨이 바뀌었다(UE PhysicsVolumeChanged — 기본은 아무것도 하지 않는다).
    // newVolume은 PhysicsVolume Actor거나 null(기본 볼륨)이다.
    virtual void OnPhysicsVolumeChanged(ObjectHandle newVolume) noexcept {
        (void)newVolume;
    }
    Result<void> OnAwake() noexcept override;
    void OnStart() noexcept override;
    void OnTick(const TickContext& context) noexcept override;

    // 갱신 대상의 월드 위치·회전이다(대상이 없으면 0·단위).
    Vec3d UpdatedLocation() const noexcept;
    Quatd UpdatedRotation() const noexcept;

    // 갱신 대상의 소유 Actor다(대상이 없거나 소유가 없으면 null — UE UpdatedComponent->GetOwner()).
    ObjectHandle UpdatedOwner() const noexcept;

    // 갱신 대상이 물리 시뮬레이션 중인 Primitive인지다(UE UpdatedComponent->IsSimulatingPhysics()).
    bool IsUpdatedSimulatingPhysics() const noexcept;

    // 발사체·경로 이동의 KillZ·월드 경계 판정 결과다(UpdatedInWorld).
    enum class UpdatedWorldPresence : uint8 {
        // 판정을 통과했다(참).
        Inside,
        // 대상·World·소유 Actor가 없거나 소유가 파괴 대기다(거짓).
        Gone,
        // 소유 Actor가 KillZ 아래라 FellOutOfWorld를 불렀다(거짓).
        FellOut,
        // 대상 경계가 월드 밖이라 소유 Actor OutsideWorldBounds·충돌 끔을 했다. 부른 쪽이 자기
        // StopSimulating을 부르고 거짓을 돌려준다.
        OutsideBounds,
    };

    // 발사체·경로 이동 CheckStillInWorld의 공통 판정이다(Docs/Design/WorldSettings 3.4.4절 컴포넌트
    // 판정 1–6항): 대상·World 없음 → 경계 검사 끔(Inside) → 소유 Actor 없음·파괴 대기 →
    // checkPosition이 거짓이면 Inside(경로 이동 checkIfStillInWorld) → 소유 Actor root Z < killZ
    // (root가 없으면 건너뜀) → 대상 경계 밖.
    UpdatedWorldPresence UpdatedInWorld(bool checkPosition) noexcept;

    // 비어 있고 autoRegisterUpdatedComponent면 소유 Actor root를 쓴다.
    void AutoRegisterUpdatedComponent() noexcept;

    // MoveUpdatedComponent의 이동 선택 판이다(SafeMove·ResolvePenetration이 표지를 넘긴다 — UE
    // MoveComponentFlags 범위 대신 인자).
    virtual Result<bool> MoveUpdatedComponentWith(const Vec3d& delta, const Quatd& rotation,
                                                  bool sweep, HitResult* outHit,
                                                  const MoveOptions& options) noexcept;

    // location에 갱신 대상 형상을 inflation만큼 부풀려 놓았을 때 막는 겹침이 있는지다(UE
    // OverlapTest — 채널·응답은 대상 것, 소유 Actor와 이동 무시 목록 제외).
    // 질의를 마치지 못하면 참(막힘)이다. const가 아닌 것은 무시 목록 버퍼를 재사용하기
    // 때문이다(UE는 const).
    virtual bool OverlapTest(const Vec3d& location, const Quatd& rotation,
                             double inflation) noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "velocity", Edit, Category = "Velocity",
                   Units = "CentimetersPerSecond",
                   Help = "Current velocity of the updated component.")
    Vec3d velocity_;
    ROCKS_SETTER(AssignVelocity, velocity_)

#if ROCKS_WITH_EDITOR_DATA
    Result<void> AddLinkedFields(Guid field, EditCompanions& out) const noexcept override;
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "constrainToPlane", Edit, Category = "Planar Movement",
                   Help = "Keep movement on a plane.")
    bool constrainToPlane_ = false;
    ROCKS_SETTER(AssignConstrainToPlane, constrainToPlane_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "planeConstraintNormal", Edit,
                   Category = "Planar Movement", EnableIf = "constrainToPlane",
                   Help = "Normal of the plane when the axis setting is Custom.")
    Vec3d planeConstraintNormal_;
    ROCKS_SETTER(AssignPlaneConstraintNormal, planeConstraintNormal_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "planeConstraintOrigin", Edit,
                   Category = "Planar Movement", EnableIf = "constrainToPlane",
                   Units = "Centimeters", Help = "Point on the plane used when snapping to it.")
    Vec3d planeConstraintOrigin_;
    ROCKS_SETTER(AssignPlaneConstraintOrigin, planeConstraintOrigin_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Name = "planeConstraintAxis", Edit, Category = "Planar Movement",
        EnableIf = "constrainToPlane", DisplayName = "Plane Constraint Axis Setting",
        Help = "Axis that sets the plane normal. Custom uses the plane constraint normal.")
    PlaneConstraintAxis planeConstraintAxis_ = PlaneConstraintAxis::Custom;
    ROCKS_SETTER(AssignPlaneConstraintAxis, planeConstraintAxis_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "snapToPlaneAtStart", Edit,
                   Category = "Planar Movement", EnableIf = "constrainToPlane",
                   Help = "Move the updated component onto the plane when movement starts.")
    bool snapToPlaneAtStart_ = false;
    ROCKS_SETTER(AssignSnapToPlaneAtStart, snapToPlaneAtStart_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "autoRegisterUpdatedComponent", Edit,
                   Category = "Movement Component",
                   Help = "Use the owner root component as the updated component when none is set.")
    bool autoRegisterUpdatedComponent_ = true;
    ROCKS_SETTER(AssignAutoRegisterUpdatedComponent, autoRegisterUpdatedComponent_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "autoUpdateTickRegistration", Edit,
                   Category = "Movement Component",
                   Help = "Turn ticking off while there is no updated component.")
    bool autoUpdateTickRegistration_ = true;
    ROCKS_SETTER(AssignAutoUpdateTickRegistration, autoUpdateTickRegistration_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "tickBeforeOwner", Edit,
                   Category = "Movement Component", Help = "Tick before the owning actor.")
    bool tickBeforeOwner_ = true;
    ROCKS_SETTER(AssignTickBeforeOwner, tickBeforeOwner_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "autoRegisterPhysicsVolumeUpdates", Edit,
                   Category = "Movement Component",
                   Help = "Apply the component physics volume setting to the updated component.")
    bool autoRegisterPhysicsVolumeUpdates_ = true;
    ROCKS_SETTER(AssignAutoRegisterPhysicsVolumeUpdates, autoRegisterPhysicsVolumeUpdates_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "componentShouldUpdatePhysicsVolume", Edit,
                   Category = "Movement Component", EnableIf = "autoRegisterPhysicsVolumeUpdates",
                   Help = "Make the updated component track the physics volume it is in.")
    bool componentShouldUpdatePhysicsVolume_ = false;
    ROCKS_SETTER(AssignComponentShouldUpdatePhysicsVolume, componentShouldUpdatePhysicsVolume_)
    // 갱신 대상의 physicsVolumeChanged 구독이다.
    ROCKS_NATIVE() ObjectHandle volumeSubscribedComponent_;
    ROCKS_NATIVE() DelegateHandle volumeSubscription_;
    ROCKS_NATIVE() ObjectHandle updatedComponent_;
    // OverlapTest가 재사용하는 무시 Actor 목록이다(이동 무시 목록 + 소유 Actor).
    ROCKS_NATIVE() Array<ObjectHandle> overlapIgnoreActors_;

    // 갱신 대상의 physicsVolumeChanged를 구독한다·푼다(UE AddUniqueDynamic·RemoveDynamic).
    void SubscribePhysicsVolume() noexcept;
    void UnsubscribePhysicsVolume() noexcept;
    // 재생성된 갱신 대상으로 옮긴다: 구독·Tick 간선만 새 대상에 다시 걸고 Tick 켜짐·평면
    // 붙이기·볼륨 추적 설정은 건드리지 않는다(UE FArchiveReplaceObjectRef가 포인터만 바꾸는 것과
    // 같은 게임 상태 — ScriptRuntime 31장 32.67절 c5d3-D2).
    void RetargetForRegeneration(ObjectHandle fresh) noexcept;
};

} // namespace rocks
