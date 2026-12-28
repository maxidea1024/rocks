#pragma once

#include <ControlRig/RigAxis.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueSlot.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

// 회전, 변환, 도형의 노드가 함께 쓰는 계산이다.
namespace rocks::rig_nodes {

// 유한하지 않은 성분은 0으로 하고 NotFinite를 알린다.
void WriteVector(RigNodeContext& context, const Vec3d& value, const RigValueSlot& target) noexcept;

// 길이를 1로 맞춰 쓴다. 유한하지 않으면 기본값인 항등을 그대로 두고 NotFinite를, 길이가 0이면
// InvalidValue를 알린다.
void WriteRotation(RigNodeContext& context, const Quatd& value,
                   const RigValueSlot& target) noexcept;

// value의 길이를 1로 한다. 방향이 없으면 InvalidValue를, 유한하지 않으면 NotFinite를 알리고
// 거짓이다.
bool RequireDirection(RigNodeContext& context, Vec3d& value) noexcept;

Vec3d AxisVector(RigAxis axis) noexcept;

// 단위 벡터 from을 to로 돌리는 가장 짧은 회전이다. 반대 방향이면 from에 수직인 축 하나를 늘 같게
// 고른다.
Quatd RotationBetweenNormals(const Vec3d& from, const Vec3d& to) noexcept;

// rotation의 축과 각이다. 각은 -π보다 크고 π 이하다. 돌지 않으면 X축과 0이다. 길이는 보지 않는다.
void SplitRotation(const Quatd& rotation, Vec3d& axis, double& angle) noexcept;

// 단위 벡터 axis를 축으로 angle(라디안)만큼 도는 회전이다.
Quatd RotationAround(const Vec3d& axis, double angle) noexcept;

// 짧은 쪽으로 잰 각을 factor배 한 회전이다.
Quatd ScaledRotation(const Quatd& rotation, double factor) noexcept;

// from에서 to로 짧은 쪽을 따라 ratio만큼 간 회전이다. Core의 Slerp는 두 회전이 가까우면 선형으로
// 섞어 ratio가 0에서 1 밖이면 각이 어긋난다. 이것은 어디서나 각에 비례한다.
Quatd MixedRotation(const Quatd& from, const Quatd& to, double ratio) noexcept;

// 자리와 벡터를 parent의 안으로 옮긴다. 크기가 0인 축의 성분은 0이다.
Vec3d InverseTransformVector(const Transform3d& parent, const Vec3d& vector) noexcept;
Vec3d InverseTransformPoint(const Transform3d& parent, const Vec3d& point) noexcept;

} // namespace rocks::rig_nodes
