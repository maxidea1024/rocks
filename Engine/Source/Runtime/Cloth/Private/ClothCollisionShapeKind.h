#pragma once

#include <Base/Types.h>

namespace rocks {

// 천 충돌 형상 종류다(UE MakeImplicitObjectPtr 대상 — Docs/Design/ClothSimulation 11.2.3절).
enum class ClothCollisionShapeKind : uint8 {
    Sphere,         // UE TSphere(중심, 반경)
    Capsule,        // UE FCapsule(P0, P1, 반경)
    TaperedCapsule, // UE FTaperedCapsule(P0, P1, 반경0, 반경1)
    Box,            // UE TBox(−H, H)
    Convex          // UE FConvex(평면, 면 정점 번호, 점 — 11.5.9절)
};

} // namespace rocks
