#pragma once

#include <Core/Assert.h>
#include <Core/Math/Transform.h>

namespace rocks::cloth_solver {

// 11.7.6절·11.7.7절: 천 외부 충돌 공간의 역 C⁻¹이다 — UE (천 컴포넌트 transform.RemoveScaling())
// .Inverse(). RemoveScaling은 scale 1과 회전 정규화(Core TryNormalize)이고, InverseFast(scale 1)는
// 회전 켤레, 이동 −(R⁻¹(1 × T))다(돌린 뒤 부호). 충돌 원천과 환경이 같이 쓴다.
// clothComponentToWorld는 IsValid여야 한다(계약 — 어기면 assert).
inline Transform3d ClothExternalSpaceInverse(const Transform& clothComponentToWorld) noexcept {
    ROCKS_ASSERT(clothComponentToWorld.IsValid());
    const Result<Quatd> unit = clothComponentToWorld.rotation.TryNormalize();
    ROCKS_ASSERT(unit);
    const Quatd inverseRotation = unit.Value().Conjugate();
    const Vec3d rotated = inverseRotation.RotateVector(clothComponentToWorld.translation);
    return Transform3d(inverseRotation, -rotated, Vec3d(1.0, 1.0, 1.0));
}

} // namespace rocks::cloth_solver
