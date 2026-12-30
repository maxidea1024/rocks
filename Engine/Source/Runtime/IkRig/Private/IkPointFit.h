#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

// 점 무리가 옮겨진 것에 가장 잘 맞는 이동과 회전이다.
namespace rocks::ik_detail {

// 점들의 평균이다. points는 비어 있지 않아야 한다.
Vec3d CenterOf(Span<const Vec3d> points) noexcept;

// from의 점들을 fromCenter 둘레로 돌려 to와 가장 잘 맞게 하는 회전이다(Docs/Design/IkRig 3.5절,
// 4.4절 — UE GetRotationFromDeformedPoints). 중심에서의 거리는 보지 않고 방향만 본다. 점이 하나면
// 항등이다. 두 배열의 길이는 같아야 한다.
//
// start에서 찾기 시작한다. 답에서 반 바퀴 떨어져 있으면 움직이지 못하고, 점들이 한 선 위면 그 선
// 둘레로는 start의 것이 남는다.
Quatd FitRotation(Span<const Vec3d> from, Span<const Vec3d> to, const Vec3d& fromCenter,
                  const Vec3d& toCenter, const Quatd& start = Quatd::Identity()) noexcept;

} // namespace rocks::ik_detail
