#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::cloth_convex {

// Chaos convex 면 평면(UE TPlaneConcrete<float, 3> — 면 위 점 X와 단위 법선 n)이다
// (Docs/Design/ClothSimulation 11.5.6절). 바깥 점 p는 (p − X)·n > 0이다.
struct ClothConvexPlane {
    Vec3 point;
    Vec3 normal;
};

} // namespace rocks::cloth_convex
