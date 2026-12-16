#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::cloth_solver {

// CCD 평면 교차 후보 하나다(Docs/Design/ClothSimulation 11.6.6–11.6.7절 — UE Pair<FReal, FVec3>).
// 정렬 키 distance(상자는 거리, convex는 제곱 거리)와 교차 점이다.
struct ClothCcdHit {
    double distance = 0.0;
    Vec3d point{0.0, 0.0, 0.0};
};

} // namespace rocks::cloth_solver
