#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 점에서 body 충돌까지의 거리 결과다(UE FBodyInstance::GetSquaredDistanceToBody —
// Docs/Design/PhysicsModule 11.2.4절). PhysicsScene::DistanceToBody가 채운다:
// squaredDistance는 점에서 가장 가까운 충돌 표면 점까지 거리의 제곱(cm²)이고, closestPoint는 그
// 표면 점(월드)이다. 점이 충돌 안이면 squaredDistance는 0이고 closestPoint는 점 그대로다.
struct BodyPointDistance {
    double squaredDistance = 0.0;
    Vec3d closestPoint;
};

} // namespace rocks
