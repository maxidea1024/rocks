#pragma once

#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

// 시뮬레이션 접촉 hit 하나다(Docs/Design/PhysicsModule 5.4절·7.1.12절 — UE FCollisionNotifyInfo의
// 한쪽). 물리 장면이 step 뒤 쌓고 PhysicsResults가 PrimitiveComponent::DispatchPhysicsHit로
// 발행한다. myComponent는 notifyRigidBodyCollision을 켠 컴포넌트이고 hit.component·hit.actor는
// 상대다(otherComponent·otherActor와 같다).
struct PhysicsContactHit {
    ObjectHandle myComponent;
    ObjectHandle myActor;
    ObjectHandle otherComponent;
    ObjectHandle otherActor;
    // 이 스텝에 my 쪽 body가 받은 solver 충격량(kg·cm/s, 월드)이다. probe 접촉은 0이다.
    Vec3d normalImpulse;
    // 첫 접촉점(location·impactPoint), 상대에서 my 쪽을 향하는 법선(normal·impactNormal),
    // 침투 깊이(양수 cm), blockingHit 참이다. hit의 물리 재질·표면 종류는 상대(other) 쪽이다(UE
    // NotifyHit — PhysMaterial[1], PhysicsModule 7.1.32절 PH7b3).
    HitResult hit;
    // my 쪽 물리 재질과 표면 종류다(기본 재질이면 null·0). Rocks 추가다(UE NotifyHit는 상대 재질만
    // 넘긴다) — hit 이벤트는 아직 넘기지 않는다(쓸 곳이 생기면 그때).
    AssetId selfPhysicalMaterial{};
    uint8 selfSurfaceType = 0;
};

// 접촉 쌍 시작·끝 하나다(Docs/Design/PhysicsModule 5.4.1절 PH10 — Rocks 확장). 물리 장면이 step
// 뒤 쌓고 PhysicsResults가 PrimitiveComponent::DispatchPhysicsContactChange로 발행한다. contact의
// my 쪽이 받는 컴포넌트다. 시작이면 contact.hit·normalImpulse가 쌍 첫 접촉 값(PhysicsContactHit와
// 같은 규칙)이고, 끝이면 컴포넌트·Actor만 채운다.
struct PhysicsContactChange {
    bool began = false;
    PhysicsContactHit contact;
};

} // namespace rocks
