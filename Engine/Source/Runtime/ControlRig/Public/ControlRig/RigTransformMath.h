#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

// 계층과 노드, rig를 World에 잇는 쪽이 함께 쓰는 변환의 곱과 그
// 역이다(Docs/Design/ControlRig 2.2, 10.5절). 크기가 양수면 Core의 MultiplyDiscardShear와 같다.
// 음수인 크기가 있으면 Core는 행렬에서 회전을 뽑는데, 축마다 크기가 다르면 곱과 역이 어긋나고 0인
// 크기가 섞이면 회전을 잃는다. 여기서는 성분끼리 곱하므로 언제나 되구할 수 있다.
namespace rocks {

// 길이를 1로 한다. 길이가 0이거나 유한하지 않으면 항등이다.
Quatd NormalizedRigRotation(const Quatd& rotation) noexcept;

bool IsZeroRigScale(double scale) noexcept;
ROCKS_CONTROLRIG_API bool HasZeroRigScale(const Vec3d& scale) noexcept;

// divisor가 0에 가까우면 0이다.
double SafeRigDivide(double value, double divisor) noexcept;

// scale이 0인 축은 되구할 수 없으므로 previous의 것을 쓴다(UE CompensateZeroScale).
Vec3d KeepZeroScaleAxes(const Vec3d& value, const Vec3d& scale, const Vec3d& previous) noexcept;

// 축마다 음수면 -1, 아니면 1이다.
Vec3d RigScaleSigns(const Vec3d& scale) noexcept;

// signs로 뒤집은 공간에서 본 회전이다. 두 번 하면 처음으로 돌아온다. 예: x만 뒤집으면 왼손의 회전이
// 오른손의 회전이 된다.
Quatd MirroredRigRotation(const Quatd& rotation, const Vec3d& signs) noexcept;

// axis번째 축(0부터 2)에 수직인 거울에 비친 자리다. 거울은 원점을 지난다.
ROCKS_CONTROLRIG_API Vec3d ReflectRigPoint(const Vec3d& point, uint32 axis) noexcept;

// 거울에 비친 회전이다. 뒤집을 축 flip을 뺀 두 축은 거울에 비친 방향이고, flip은 오른손과 왼손이
// 바뀌지 않게 정해진다(UE FRigVMMirrorSettings).
ROCKS_CONTROLRIG_API Quatd ReflectRigRotation(const Quatd& rotation, uint32 axis,
                                              uint32 flip) noexcept;

// base를 parent에 붙인다. 회전의 길이는 1이다.
ROCKS_CONTROLRIG_API Transform3d PlaceRigTransform(const Transform3d& base,
                                                   const Transform3d& parent) noexcept;

// PlaceRigTransform의 역이다. 크기가 0인 축은 previous의 것이다.
ROCKS_CONTROLRIG_API Transform3d RemoveRigTransform(const Transform3d& placed,
                                                    const Transform3d& parent,
                                                    const Transform3d& previous) noexcept;

// PlaceRigTransform(value, 결과)가 placed가 되는 오프셋이다. 크기가 0인 축은 previous의 것이다.
Transform3d OffsetForPlace(const Transform3d& placed, const Transform3d& value,
                           const Transform3d& previous) noexcept;

// PlaceRigTransform(value, 결과)가 항등이 되는 것이다. 크기가 0인 축은 자리도 크기도 0이다. 축마다
// 크기의 절댓값이 다르고 돌아가 있으면 UE처럼 근사다.
Transform3d InverseRigTransform(const Transform3d& value) noexcept;

} // namespace rocks
