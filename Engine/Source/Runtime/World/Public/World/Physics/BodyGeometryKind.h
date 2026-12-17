#pragma once

#include <Base/Types.h>

namespace rocks {

// body 형상 원소 종류다(Docs/Design/PhysicsModule 2.4절, 7.1.21절 — UE FKShapeElem 종류, Cylinder는
// Rocks 추가 — Docs/Design/CylinderShape 4.5절 CY2).
enum class BodyGeometryKind : uint8 {
    None,
    Box,
    Sphere,
    Capsule,
    TaperedCapsule,
    // 점에서 만든 볼록 hull이다(7.1.27절 — BodyShapeElement::convex).
    Convex,
    // 삼각형 메시다(7.1.29절 — BodyShapeElement::triangles, 정적·Kinematic 시뮬레이션만).
    TriangleMesh,
    // 원기둥이다(CY2 — radius·halfHeight, 축은 원소 +Z, Dynamic body는 Warning).
    Cylinder,
    // heightfield다(PhysicsModule 12장 PH13 — BodyShapeElement::heightfield, 지형 충돌, Static
    // body만).
    Heightfield
};

// 볼록 원소 종류인지다(UE FImplicitObject::IsConvex). 질의 형상·놓는 형상·거리 대상은 볼록
// 원소만이다. 볼록 종류를 양성 목록으로 고르므로 볼록이 아닌 종류(삼각형 메시, 뒤에 더할
// heightfield)는 따로 적지 않아도 거짓이다.
//
// 사용 예:
//   if (!IsConvexGeometryKind(element.kind)) {
//       continue; // 삼각형 메시는 놓는 형상이 될 수 없다
//   }
constexpr bool IsConvexGeometryKind(BodyGeometryKind kind) noexcept {
    switch (kind) {
    case BodyGeometryKind::Box:
    case BodyGeometryKind::Sphere:
    case BodyGeometryKind::Capsule:
    case BodyGeometryKind::TaperedCapsule:
    case BodyGeometryKind::Convex:
    case BodyGeometryKind::Cylinder:
        return true;
    case BodyGeometryKind::None:
    case BodyGeometryKind::TriangleMesh:
    case BodyGeometryKind::Heightfield:
        break;
    }

    return false;
}

} // namespace rocks
