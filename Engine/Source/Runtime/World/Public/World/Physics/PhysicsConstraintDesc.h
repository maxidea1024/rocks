#pragma once

#include <Core/Math/Transform.h>
#include <World/Physics/ConstraintDrives.h>
#include <World/Physics/ConstraintLimits.h>
#include <World/Physics/PhysicsBodyHandle.h>

namespace rocks {

// 두 body 사이 constraint를 만드는 값이다(UE FConstraintInstance —
// Docs/Design/PhysicsModule 8.2절).
//
// child는 UE body 1(자식 — ConstraintActor1·ComponentName1), parent는 UE body 2(부모)다. 한쪽이
// null이면 그쪽은 월드에 고정된다(둘 다 null은 오류). 자식이 null이면 장면이 UE처럼 둘을 바꿔 있는
// body를 자식으로 둔다.
//
// childFrame·parentFrame은 constraint frame을 각 body 원점 공간에서 준다(null 쪽은 월드 공간).
// X축이 Twist 축(UE PriAxis), Y축이 UE SecAxis다. scale은 쓰지 않는다 — UE처럼 frame 위치와
// limits.linearLimit에 컴포넌트 scale을 곱해 넘긴다(UE bScaleLinearLimits).
//
// drives는 위치·속도·자세 drive다(PH8c — ConstraintDrives, 기본은 모두 꺼짐).
//
// disableCollision이면 두 body가 서로 충돌하지 않는다(UE bDisableCollision — 월드 고정이면 뜻
// 없음).
//
// 사용 예:
//   PhysicsConstraintDesc desc;
//   desc.child = doorBody;
//   desc.parent = frameBody;
//   desc.childFrame = Transform(Quatd::Identity(), Vec3d(0.0, -50.0, 0.0), Vec3d::One()); // cm
//   desc.parentFrame = Transform(Quatd::Identity(), Vec3d(0.0, 50.0, 0.0), Vec3d::One());
//   desc.limits.twist = ConstraintMotion::Limited;
//   desc.disableCollision = true;
//   auto handle = scene.CreateConstraint(desc);
struct PhysicsConstraintDesc {
    PhysicsBodyHandle child;
    PhysicsBodyHandle parent;
    Transform childFrame;
    Transform parentFrame;
    ConstraintLimits limits;
    ConstraintDrives drives;
    bool disableCollision = false;
};

} // namespace rocks
