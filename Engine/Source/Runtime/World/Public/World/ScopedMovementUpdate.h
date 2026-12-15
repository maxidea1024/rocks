#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/TeleportMode.h>

namespace rocks {

class World;

// 묶은 이동 갱신 범위의 동작이다(UE EScopedUpdate — Docs/Design/PhysicsModule 11.3.1절). 그룹
// 갱신(UE DeferredGroupUpdates — 실험 기능, 기본 꺼짐)은 들이지 않는다.
enum class ScopedUpdateMode : uint8 {
    // 갱신을 미루지 않는다(RevertMove·HasMoved만 쓰는 범위).
    Immediate,
    // 범위가 끝날 때까지 transform 통지·overlap 갱신·막는 hit 발행을 미룬다.
    Deferred
};

// 묶은 이동 갱신 범위다(UE FScopedMovementUpdate — Docs/Design/PhysicsModule 11.3절). Deferred
// 범위 안에서 컴포넌트를 여러 번 옮기면 transform 통지(body 자세·render 변환·내비 통지 —
// OnTransformUpdated)·overlap 갱신·막는 hit 발행을 미뤘다가, 가장 바깥 범위가 끝날 때 한 번에
// 한다(지나치기만 한 겹침의 시작·끝 알림도 그때 낸다). 범위가 겹치면 안쪽 범위의 몫은 바깥
// 범위에 합쳐진다. 범위 안에서도 컴포넌트·자손의 위치 getter는 새 값이고, 자기 body를 보는
// 질의(LineTraceComponent 등)는 옛 body 자세를 본다(UE와 같다).
//
// 스택에만 둔다(복사·이동·heap 생성 금지). 생성자·메서드·소멸자는 컴포넌트를 World에서 다시
// 빌린다(같은 컴포넌트를 빌린 With 콜백 안에서도 된다 — 알림 hook이 같은 컴포넌트에 새 범위를
// 열 수 있다). 다시 빌리기가 없는 객체 말고 다른 이유로 실패하면 Error 진단
// ScopedMovementContract다.
//
// 사용 예(실패하면 되돌리는 계단 오르기 — UE CharacterMovementComponent::StepUp):
//   ScopedMovementUpdate step(world, capsule);
//   (void)world.With<PrimitiveComponent>(capsule, [&](PrimitiveComponent& c) noexcept {
//       return c.MoveComponent(up, rotation, true, &hit);
//   });
//   if (!stepped) {
//       step.RevertMove(); // 범위 시작 자리로, 미룬 겹침·hit는 버린다
//   }
//
// 오류: component가 null이거나 없는 객체(옛 세대)면 아무것도 하지 않는 범위다. 살아 있는 객체가
// SceneComponent가 아니면 Error 진단 ScopedMovementContract와 함께 아무것도 하지 않는 범위다.
// 미루는 범위 안에서 Immediate를 만들면 Deferred로 바꾸고 Error 진단이다.
class ROCKS_WORLD_API ScopedMovementUpdate {
public:
    ScopedMovementUpdate(World& world, ObjectHandle component,
                         ScopedUpdateMode mode = ScopedUpdateMode::Deferred) noexcept;
    ~ScopedMovementUpdate();

    ScopedMovementUpdate(const ScopedMovementUpdate&) = delete;
    ScopedMovementUpdate& operator=(const ScopedMovementUpdate&) = delete;
    ScopedMovementUpdate(ScopedMovementUpdate&&) = delete;
    ScopedMovementUpdate& operator=(ScopedMovementUpdate&&) = delete;
    static void* operator new(decltype(sizeof(0))) = delete;
    static void* operator new[](decltype(sizeof(0))) = delete;

    // 갱신을 미루는 범위인지다(UE IsDeferringUpdates). 아무것도 하지 않는 범위면 거짓이다.
    bool IsDeferringUpdates() const noexcept {
        return depth_ != 0;
    }

    // 컴포넌트를 범위 시작 상대 transform으로 되돌리고 이 범위 몫의 미룬 겹침·hit를 버린다(UE
    // RevertMove — 11.3.6절). Immediate 범위면 통지·overlap 갱신이 바로 된다. 안쪽 범위가 살아
    // 있는 바깥 범위에서 부르면 Error 진단 ScopedMovementContract이고 아무것도 하지 않는다. 범위
    // 중 다른 부모로 다시 붙었으면 Warning 진단 ScopedRevertReparented와 함께 새 부모 기준으로
    // 되돌린다.
    void RevertMove() noexcept;

    // 범위 안에서 overlap 갱신이 미뤄졌거나 옮겼는지다. testTransform이면 월드 transform이 시작과
    // 다른지도 본다(UE HasMoved(EHasMovedTransformOption)).
    bool HasMoved(bool testTransform = true) const noexcept;

    // 월드 transform(위치·회전·scale 성분)이 시작 값과 SmallNumber(1e-8) 안에서 다른지다(UE
    // IsTransformDirty — 회전은 부호 반대도 같다). 아무것도 하지 않는 범위면 거짓이다.
    bool IsTransformDirty() const noexcept;

    // 범위 안 이동 방식 중 큰 쪽이다(UE GetTeleportType). 미루지 않는 범위면 None이다.
    TeleportMode GetTeleport() const noexcept;

    // 범위 시작 월드 transform이다(UE GetInitialTransform).
    const Transform& GetInitialTransform() const noexcept {
        return initialWorld_;
    }

    // 범위의 컴포넌트다(아무것도 하지 않는 범위면 null — UE GetOwner).
    ObjectHandle GetComponent() const noexcept {
        return component_;
    }

private:
    World* world_;
    ObjectHandle component_;
    // 컴포넌트 범위 기록의 깊이(1부터)다. 0이면 미루지 않는 범위다.
    usize depth_ = 0;
    // 컴포넌트가 준 범위 번호다(깊이가 같은 새 범위와 구별 — 11.3.2절).
    uint64 serial_ = 0;
    Transform initialRelative_;
    Transform initialWorld_;
    ObjectHandle initialParent_;
};

} // namespace rocks
