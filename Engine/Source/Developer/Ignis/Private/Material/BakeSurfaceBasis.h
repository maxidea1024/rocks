#pragma once

#include <Core/Math/Vector3.h>

// world 접선 기저다(Docs/Design/Ignis 14.9.3절 — 런타임 StaticMeshTangentBasis와 같은 값). 꼭짓점
// 값이거나 보간한 값이다(보간 뒤 정규화하지 않는다 — 런타임 varying과 같다).
namespace rocks::bake_material {

struct BakeSurfaceBasis {
    Vec3 tangent;
    Vec3 normal;
    // 쌍법선 부호 × 행렬식 부호다(UnMirrored).
    float sign = 1.0f;

    // 쌍법선이다(StaticMeshTangentToWorld의 가운데 행 — cross(N′, T′) × 부호).
    Vec3 Binormal() const noexcept {
        return Cross(normal, tangent) * sign;
    }
};

} // namespace rocks::bake_material
