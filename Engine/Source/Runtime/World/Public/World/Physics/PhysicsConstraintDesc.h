#pragma once

#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/ConstraintBreakSettings.h>
#include <World/Physics/ConstraintDrives.h>
#include <World/Physics/ConstraintLimits.h>
#include <World/Physics/PhysicsBodyHandle.h>
#include <World/Physics/PhysicsConstraintHandle.h>

namespace rocks {

class World;

// constraint 끊김 통지다(UE OnConstraintBroken — Docs/Design/PhysicsModule 8.5절). 끊긴 고정 스텝
// 뒤 PhysicsResults가 자세 반영 전에 게임 스레드에서 부른다(UE 순서: 끊김 → 이동·깨움 → hit).
// owner는 desc.owner 그대로이고(사라졌는지는 받는 쪽이 본다) constraint는 아직 살아 있어 읽을 수
// 있고 지워도 된다(body·컴포넌트도 지워도 된다). 앞 통지가 지운 constraint는 부르지 않는다.
// World·물리 장면을 끝내면 안 된다(그 프레임의 남은 결과 반영을 버리고 Error 로그다).
using PhysicsConstraintBrokenFn = void (*)(World& world, ObjectHandle owner,
                                           PhysicsConstraintHandle constraint) noexcept;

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
// breaking은 끊김 문턱이다(기본 꺼짐). 끊기면 onBroken(null이면 통지 없음)을 owner와 함께 부른다.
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
    ConstraintBreakSettings breaking;
    bool disableCollision = false;
    ObjectHandle owner;
    PhysicsConstraintBrokenFn onBroken = nullptr;
};

} // namespace rocks
