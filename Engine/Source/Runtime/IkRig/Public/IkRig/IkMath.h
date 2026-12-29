#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <IkRig/IkAxis.h>

// 솔버와 리타깃이 함께 쓰는 벡터 계산이다. 방향을 정할 수 없으면 0 벡터나 항등 회전을 준다.
namespace rocks::ik_math {

// 단위 벡터다. 1e-4보다 짧으면 0 벡터다(UE GetSafeNormal의 기본 기준).
ROCKS_IKRIG_API Vec3d SafeNormal(const Vec3d& vector) noexcept;

// from의 방향을 to의 방향으로 돌리는 가장 짧은 회전이다. 길이는 상관없다. 어느 하나가 너무
// 짧으면 항등이다.
ROCKS_IKRIG_API Quatd RotationBetween(const Vec3d& from, const Vec3d& to) noexcept;

// axis(단위) 둘레로 from을 to 쪽으로 돌리는 각이다(라디안, −π–π). 둘을 axis에 수직인 면에 놓고
// 잰다. 어느 하나가 axis와 나란하면 0이다.
ROCKS_IKRIG_API double AngleAround(const Vec3d& axis, const Vec3d& from, const Vec3d& to) noexcept;

// 성분을 직선으로 섞고 정규화한 회전이다(UE FQuat::FastLerp). 짧은 쪽으로 돈다. alpha가 1이면
// to와 같은 회전이다.
ROCKS_IKRIG_API Quatd BlendRotation(const Quatd& from, const Quatd& to, double alpha) noexcept;

// rotation으로 돌린 축이다. None이면 0 벡터다.
ROCKS_IKRIG_API Vec3d AxisOf(const Quatd& rotation, IkAxis axis) noexcept;

// 길이를 1로 맞춘다. 맞출 수 없으면 그대로다.
ROCKS_IKRIG_API Quatd Renormalize(const Quatd& rotation) noexcept;

// 축마다 정도를 곱한 회전이다. 각은 X, Y, Z 축의 순서로 잰다(UE Euler).
ROCKS_IKRIG_API Quatd ScaleRotation(const Quatd& rotation, const Vec3& axisAlpha) noexcept;

} // namespace rocks::ik_math
