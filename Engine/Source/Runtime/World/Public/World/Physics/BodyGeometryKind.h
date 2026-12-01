#pragma once

#include <Base/Types.h>

namespace rocks {

// body 형상 원소 종류다(Docs/Design/PhysicsModule 2.4절, 7.1.21절 — UE FKShapeElem 종류).
// Cylinder(CY2)는 그 단계에서 더한다.
enum class BodyGeometryKind : uint8 {
    None,
    Box,
    Sphere,
    Capsule,
    TaperedCapsule,
    // 점에서 만든 볼록 hull이다(7.1.27절 — BodyShapeElement::convex).
    Convex,
    // 삼각형 메시다(7.1.29절 — BodyShapeElement::triangles, 정적·Kinematic 시뮬레이션만).
    TriangleMesh
};

} // namespace rocks
