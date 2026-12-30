#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <ProceduralMesh/ProceduralMeshTangent.h>

namespace rocks {

// 실행 중 만드는 메시 구간의 정점 하나다(UE FProcMeshVertex). 위치는 컴포넌트 공간 cm다. 법선과
// 접선은 단위 벡터여야 한다.
ROCKS_STRUCT()
struct ProceduralMeshVertex {
    ROCKS_GENERATED_BODY()

    friend constexpr bool operator==(const ProceduralMeshVertex&,
                                     const ProceduralMeshVertex&) noexcept = default;

    ROCKS_PROPERTY(Edit, Category = "Vertex")
    Vec3 position;
    ROCKS_PROPERTY(Edit, Category = "Vertex")
    Vec3 normal{0.0f, 0.0f, 1.0f};
    ROCKS_PROPERTY(Edit, Category = "Vertex")
    ProceduralMeshTangent tangent;
    ROCKS_PROPERTY(Edit, Category = "Vertex")
    Color color{255, 255, 255, 255};
    // UV 채널 0–3이다.
    ROCKS_PROPERTY(Edit, Category = "Vertex")
    Vec2 uv0;
    ROCKS_PROPERTY(Edit, Category = "Vertex")
    Vec2 uv1;
    ROCKS_PROPERTY(Edit, Category = "Vertex")
    Vec2 uv2;
    ROCKS_PROPERTY(Edit, Category = "Vertex")
    Vec2 uv3;
};

} // namespace rocks
