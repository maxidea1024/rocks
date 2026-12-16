#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Cloth/ClothEnvironmentConvex.h>

namespace rocks {

struct SimpleCollision;
enum class CollisionComplexity : uint8;

// 환경 질의 결과 body 하나, 또는 weld body의 한 부분이다(UE FBodyInstance와 그 형상 목록 —
// Docs/Design/ClothSimulation 11.7.7절·13.4.8절). AppendClothEnvironmentCollision의 입력이다.
// 가리키는 값은 그 호출 동안만 살아 있으면 된다.
struct ClothEnvironmentBody {
    // body 컴포넌트의 단순 충돌이다(scale 전 cm — UE FKAggregateGeom). 검증된 값이어야 하고
    // null이면 계약 위반이다.
    const SimpleCollision* geometry = nullptr;
    // geometry->convexes 차례의 convex 캐시(BuildClothEnvironmentConvex)다. 수가 같아야 한다.
    Span<const ClothEnvironmentConvex> convexes;
    // 단순·복잡 쓰임이다. Default는 Mesh ResolveCollisionComplexity로 푼다.
    CollisionComplexity complexity{};
    // 복잡 충돌 삼각형 메시 수다(UE TriMeshGeometries.Num()). 형상 수에만 쓴다.
    uint32 triangleMeshCount = 0;
    // body 컴포넌트 → 월드다(scale 포함 — UE 컴포넌트 transform과 body Scale3D).
    Transform componentToWorld;
};

} // namespace rocks
