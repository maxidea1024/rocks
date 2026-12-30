#pragma once

#include <Core/Math/Vector3.h>

// 두 마디를 삼각형으로 바로 푸는 식이다. 팔다리(SolveLimb)와 두 마디 IK(SolveTwoBoneIk)가 함께
// 쓴다.
namespace rocks::ik_detail {

// root에서 goal로 가는 방향이다(단위). 목표가 root에 있으면 end가 있던 쪽, 그것도 없으면 joint가
// 있던 쪽이다. 모두 겹쳐 있으면 0 벡터다.
Vec3d TwoBoneDirection(const Vec3d& root, const Vec3d& joint, const Vec3d& end,
                       const Vec3d& goal) noexcept;

// joint와 end를 놓는다. direction은 TwoBoneDirection의 것이고, bend는 관절이 굽을 방향이다(단위,
// direction에 수직). distance가 닿지 않는 거리면 가장 가까운 자리에 놓는다. 다 펴면 bend는 쓰지
// 않는다.
void PlaceTwoBones(const Vec3d& root, const Vec3d& direction, const Vec3d& bend, double upperLength,
                   double lowerLength, double distance, Vec3d& joint, Vec3d& end) noexcept;

} // namespace rocks::ik_detail
