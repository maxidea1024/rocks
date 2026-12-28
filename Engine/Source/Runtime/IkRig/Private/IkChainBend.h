#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

// 곧은 사슬을 굽히는 방향이다. 곧은 사슬은 어느 쪽으로 굽을지 스스로 알 수 없다.
namespace rocks::ik_detail {

// 관절이 사슬의 선에서 이보다 가까우면 굽은 쪽을 모르는 것으로 본다(cm).
inline constexpr double MinimumBendOffset = 0.01;

// 시작 본의 축으로 정한 굽을 방향이다(단위, limbDirection에 수직). 다리와 나란하지 않은 첫 축을
// 쓴다. 본의 자세가 조금 흔들려도 같은 쪽이 나온다.
Vec3d StraightLimbBend(const Vec3d& limbDirection, const Quatd& startRotation) noexcept;

// 처음과 end를 잇는 선에서 가장 멀리 벗어난 관절이다. 가운데 관절이 없으면 0이다.
usize FarthestFromLine(Span<const Vec3d> joints, const Vec3d& end, double& distance) noexcept;

// 관절 count개인 사슬을 굽힐 때 joint번을 미는 거리다. 이미 충분히 굽었으면 0이다.
double StraightChainPush(usize joint, usize count, double offset, double chainLength) noexcept;

// 거의 곧은 사슬의 가운데 관절을 direction으로 조금 민다. 길이를 맞춰 가며 접는 풀이(FABRIK)는
// 직선에 놓인 관절을 직선 밖으로 내보내지 못한다. offset은 지금 벗어난 거리다. 이미 충분히 굽었으면
// 그대로 둔다. 뼈의 길이는 지키지 않으므로 미리 재 두어야 한다.
void BendStraightChain(Span<Vec3d> joints, const Vec3d& direction, double offset,
                       double chainLength) noexcept;

} // namespace rocks::ik_detail
