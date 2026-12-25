#pragma once

#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 휘는 메시 한 자리의 단면 좌표계다(UE CalcSliceTransform의 결과 —
// Docs/Design/EngineRuntime 46.3절). axes[i]는 메시 i번 축이 놓이는 컴포넌트 local 방향이다.
// quaternion 대신 축 벡터 셋을 두는 까닭은 진행 방향과 up이 나란할 때다: 단면의 두 축이 0 벡터가
// 되어 단면이 한 점으로 준다. quaternion은 그 값을 나타내지 못한다(ERD237).
//
// 사용 예:
//   const SplineMeshSlice slice = curve.SliceAt(50.0);
//   const Vec3d edge = slice.TransformPoint(Vec3d(0.0, 100.0, 0.0));
struct SplineMeshSlice {
    Vec3d axes[3] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
    Vec3d scale = Vec3d::One();
    Vec3d origin;

    Vec3d TransformVector(const Vec3d& vector) const noexcept {
        return axes[0] * (vector.x * scale.x) + axes[1] * (vector.y * scale.y) +
               axes[2] * (vector.z * scale.z);
    }

    Vec3d TransformPoint(const Vec3d& point) const noexcept {
        return origin + TransformVector(point);
    }

    // 가장 큰 축 배율의 절댓값이다(UE FTransform::GetMaximumAxisScale — 구와 캡슐의 반지름).
    double MaxAbsScale() const noexcept {
        return scale.MaxAbsComponent();
    }

    // 회전·배율·위치로 바꾼 값이다. 단면이 한 점으로 준 자리(위 설명)에서는 진행 축만 맞춘
    // 회전이다.
    ROCKS_WORLDINTEGRATION_API Transform ToTransform() const noexcept;
};

} // namespace rocks
