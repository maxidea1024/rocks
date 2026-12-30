#pragma once

#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Physics/PhysicsVolumeTypes.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Volume.h>

namespace rocks {

class SceneComponent;

// 캐릭터 이동에 영향을 주는 영역이다(UE APhysicsVolume — Docs/Design/EngineRuntime 35.14절). 물·
// 유체 마찰·종단 속도 영역을 만든다. root는 선언 BoxComponent(반 크기 100, profile
// OverlapAllDynamic — Shape 기본)다. 컴포넌트는 shouldUpdatePhysicsVolume일 때 overlap 갱신마다
// 자기가 든 볼륨 가운데 priority가 가장 큰 것을 고른다(SceneComponent::UpdatePhysicsVolume). 볼륨이
// 없으면 기본 볼륨(null handle — DefaultPhysicsVolumeProperties)이다.
//
// 사용 예(수영장):
//   auto pool = world.SpawnActor<PhysicsVolume>(SpawnParams::At(transform));
//   (void)world.With<PhysicsVolume>(pool.Value(), [](PhysicsVolume& volume) noexcept {
//       volume.SetWaterVolume(true);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLD_API PhysicsVolume : public Volume {
    ROCKS_GENERATED_BODY()

public:
    // 기본 상자 반 크기(cm)다(UE 기본 brush UCubeBuilder 200 × 200 × 200).
    static constexpr double DefaultVolumeHalfExtent = 100.0;

    explicit PhysicsVolume(Allocator& allocator) noexcept
        : Volume(allocator), touchingComponents_(allocator) {
    }

    // 선언 root BoxComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle CollisionComponentHandle() const noexcept {
        return collisionComponent.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    // 이동이 읽는 값 묶음이다.
    PhysicsVolumeProperties Properties() const noexcept;

    double TerminalVelocity() const noexcept {
        return terminalVelocity_;
    }

    // 종단 속도(cm/s)다. 이동은 절댓값을 쓴다(UE). 오류: 비유한 값(InvalidArgument).
    Result<void> SetTerminalVelocity(double terminalVelocity) noexcept;

    double FluidFriction() const noexcept {
        return fluidFriction_;
    }

    // 유체 마찰이다. 오류: 비유한 값(InvalidArgument).
    Result<void> SetFluidFriction(double fluidFriction) noexcept;

    int32 Priority() const noexcept {
        return priority_;
    }

    // 겹친 볼륨 가운데 큰 값이 이긴다. 바꿔도 컴포넌트는 다음 overlap 갱신 때 다시 고른다.
    void SetPriority(int32 priority) noexcept {
        priority_ = priority;
    }

    bool IsWaterVolume() const noexcept {
        return waterVolume_;
    }

    void SetWaterVolume(bool water) noexcept {
        waterVolume_ = water;
    }

    bool PhysicsOnContact() const noexcept {
        return physicsOnContact_;
    }

    // 참이면 닿기만 해도 영향을 준다. 거짓이면 컴포넌트 위치(원점)가 안이어야 한다.
    void SetPhysicsOnContact(bool onContact) noexcept {
        physicsOnContact_ = onContact;
    }

    // 겹친 것으로 알려진 component가 이 볼륨의 규칙에 맞는지다(UE IsOverlapInVolume —
    // PhysicsVolume.cpp:107). physicsOnContact면 참, 아니면 root Shape까지 component 위치의 거리가
    // 0일 때 참이다(거리를 못 재면 거짓). root가 Primitive가 아니면 참이다(UE와 같다).
    bool IsOverlapInVolume(const SceneComponent& component) const noexcept;

    // channel 채널의 반지름 0 구 overlap 질의(막음 무시)가 이 볼륨 root를 맞히는지다(Scene 판
    // UpdatePhysicsVolume — UE SceneComponent.cpp:3200의 OverlapMultiByChannel). root Shape의 질의
    // 충돌이 켜져 있고 channel 응답이 Overlap이며 point가 형상 안(경계 포함)이면 참이다. root가
    // Shape가 아니면 거짓이다.
    bool OverlapsPointQuery(const Vec3d& point, CollisionChannel channel) const noexcept;

    // 월드에서 빠지는 중인지다(EndPlay — 이 동안 볼륨 고르기의 후보가 아니다).
    bool IsLeavingWorld() const noexcept {
        return leavingWorld_;
    }

    // 중력 Z(cm/s²)다(UE GetGravityZ — World 중력).
    double GravityZ() const noexcept;

    // actor의 컴포넌트가 이 볼륨을 지금 볼륨으로 골랐다·떠났다(UE ActorEnteredVolume·
    // ActorLeavingVolume — 기본은 아무것도 하지 않는다). 컴포넌트마다 불릴 수 있다.
    virtual void OnActorEnteredVolume(ObjectHandle actor) noexcept {
        (void)actor;
    }

    virtual void OnActorLeavingVolume(ObjectHandle actor) noexcept {
        (void)actor;
    }

protected:
    // World 목록에 넣는다(UE PostInitializeComponents → AddPhysicsVolume). 저장 값이 비유한이면
    // Warning 뒤 기본값이다.
    Result<void> OnFrameworkPostAwake() noexcept final;
    // World 목록에서 빼고 root와 겹친 컴포넌트의 볼륨을 다시 고른다(UE EndPlay —
    // PhysicsVolume.cpp:63).
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept final;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> collisionComponent;

private:
    ROCKS_PROPERTY(Name = "terminalVelocity", Edit, Category = "CharacterMovement",
                   Units = "CentimetersPerSecond",
                   Help = "Terminal velocity of falling characters inside this volume.")
    double terminalVelocity_ = DefaultPhysicsVolumeTerminalVelocity;
    ROCKS_PROPERTY(Name = "priority", Edit, Category = "CharacterMovement",
                   Help = "Which volume wins where volumes overlap (higher wins).")
    int32 priority_ = 0;
    ROCKS_PROPERTY(Name = "fluidFriction", Edit, Category = "CharacterMovement",
                   Help = "Friction applied to character movement through this volume.")
    double fluidFriction_ = DefaultPhysicsVolumeFluidFriction;
    ROCKS_PROPERTY(Name = "waterVolume", Edit, Category = "CharacterMovement",
                   Help = "The volume contains a fluid like water. Characters swim in it.")
    bool waterVolume_ = false;
    ROCKS_PROPERTY(Name = "physicsOnContact", Edit, Category = "Volume",
                   Help = "Affect components that only touch the volume. Otherwise the "
                          "component origin must be inside.")
    bool physicsOnContact_ = false;
    ROCKS_NATIVE() bool leavingWorld_ = false;
    // EndPlay가 볼륨을 다시 고를 컴포넌트를 복사해 두는 목록이다.
    ROCKS_NATIVE() Array<ObjectHandle> touchingComponents_;
};

} // namespace rocks
