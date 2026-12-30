#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::cloth_solver {

// UE UE_PI(float 상수)다.
inline constexpr float ClothCollisionPiFloat = 3.1415926535897932f;
// UE GlobalVectorConstants::DEG_TO_RAD(UE_PI / 180.f — float 나누기)다. double 행렬도 이 float 값을
// 넓혀 쓴다(11.2.4절).
inline constexpr float ClothCollisionDegreesToRadiansFloat = ClothCollisionPiFloat / 180.0f;

// 11.2.4절: UE FRotator::RotateVector(UpVector) = FRotationMatrix(rotation)의 2행이다. sin·cos는
// deterministic(double)이고 각은 감지 않는다. UE는 행렬 VectorTransformVector로 0 × 원점 행(+0)을
// 마지막에 더하므로 성분마다 + 0.0을 해 −0을 +0으로 맞춘다.
inline Vec3d ClothCollisionUpAxis(const Rotator<double>& rotation) noexcept {
    const double toRadians = static_cast<double>(ClothCollisionDegreesToRadiansFloat);
    const double sp = deterministic::Sin(rotation.pitch * toRadians);
    const double cp = deterministic::Cos(rotation.pitch * toRadians);
    const double sy = deterministic::Sin(rotation.yaw * toRadians);
    const double cy = deterministic::Cos(rotation.yaw * toRadians);
    const double sr = deterministic::Sin(rotation.roll * toRadians);
    const double cr = deterministic::Cos(rotation.roll * toRadians);
    return Vec3d(-(cr * sp * cy + sr * sy) + 0.0, (cy * sr - cr * sp * sy) + 0.0, cr * cp + 0.0);
}

} // namespace rocks::cloth_solver
