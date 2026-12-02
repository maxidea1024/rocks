#pragma once

#include <Base/Types.h>

namespace rocks {

// 장면 질의 형상의 종류다(Docs/Design/PhysicsModule 4.3절 — UE ECollisionShape).
enum class CollisionShapeKind : uint8 {
    // 형상 없음(line trace)이다.
    Line,
    Box,
    Sphere,
    // 축은 형상 로컬 +Z다.
    Capsule,
    // Rocks 추가(CylinderShape 4.5절 CY2 — 정확한 원기둥 질의). 축은 형상 로컬 +Z다.
    Cylinder
};

} // namespace rocks
