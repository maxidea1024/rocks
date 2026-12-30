#pragma once

#include <Collision/ConstraintBreakSettings.h>
#include <Collision/ConstraintDrives.h>
#include <Collision/ConstraintLimits.h>
#include <Core/Math/Transform.h>

// constraint 값 검증이다(Docs/Design/PhysicsModule 8.4절, 9.3절 — PH9b). 물리 장면
// CreateConstraint·Set* 함수와 physics asset 검증이 같은 범위를 쓴다(장면이 받지 않는 값을 에셋이
// 통과시키지 않는다).
//
// 사용 예(에셋 검증):
//   if (!IsValidConstraintLimits(constraint.defaults.limits)) { /* CorruptData */ }
//
// 스레드: 값만 읽는다.
namespace rocks {

// 값 상한이다: Chaos 배율(soft 각 한계 stiffness x100000까지)·cm → m를 거쳐 Jolt float에 넣어도
// 유한하게 남는다(1e30 x 1e5 = 1e35 < float 최대).
inline constexpr double ConstraintMaxValue = 1.0e30;
// UE 각 한계 범위 상한(도 — FConeConstraint·FTwistConstraint ClampMax)이다.
inline constexpr double ConstraintMaxAngularLimitDegrees = 180.0;
// frame 회전 정규화 허용 오차다(Transform::IsValid 기본과 같다).
inline constexpr double ConstraintFrameRotationTolerance = 1.0e-4;
// frame scale이 1로 보이는 허용 오차다.
inline constexpr double ConstraintFrameScaleTolerance = 1.0e-6;

// 한계 값이 범위 안인지다: 운동 종류가 Free·Limited·Locked, 선형 한계·soft 값이 유한한
// [0, ConstraintMaxValue], soft restitution 1 이하, 각 한계 [0, 180]도.
ROCKS_COLLISION_API bool IsValidConstraintLimits(const ConstraintLimits& limits) noexcept;

// drive 값이 범위 안인지다: 각 drive 방식이 Slerp·TwistAndSwing, stiffness·damping·maxForce가
// 유한한 [0, ConstraintMaxValue], 목표 위치·속도·자세·각속도 성분이 절댓값 ConstraintMaxValue 안.
ROCKS_COLLISION_API bool IsValidConstraintDrives(const ConstraintDrives& drives) noexcept;

// 끊김 문턱이 유한한 [0, ConstraintMaxValue]인지다.
ROCKS_COLLISION_API bool
IsValidConstraintBreakSettings(const ConstraintBreakSettings& breaking) noexcept;

// constraint frame이 쓸 수 있는지다: 위치·회전 유한, 회전 정규화, 위치 성분이 절댓값
// ConstraintMaxValue 안, scale 1(frame은 위치·회전만 쓴다 — 호출자가 scale을 위치·한계에 곱해
// 넘기므로 곱하지 않은 scale을 조용히 버리지 않는다, 8.2절).
ROCKS_COLLISION_API bool IsValidConstraintFrame(const Transform& frame) noexcept;

} // namespace rocks
