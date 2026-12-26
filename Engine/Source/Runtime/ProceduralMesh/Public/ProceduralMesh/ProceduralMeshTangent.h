#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// 정점의 접선이다(UE FProcMeshTangent). 쌍법선은 Cross(normal, direction)이고, flipBitangent면 그
// 반대다. UV가 뒤집힌(거울) 면에서 true가 된다.
//
// 사용 예:
//   vertex.tangent = ProceduralMeshTangent{Vec3(0.0f, 1.0f, 0.0f), false};
ROCKS_STRUCT(ScriptType)
struct ProceduralMeshTangent {
    ROCKS_GENERATED_BODY()

    constexpr ProceduralMeshTangent() noexcept = default;

    constexpr ProceduralMeshTangent(const Vec3& directionValue, bool flipValue = false) noexcept
        : direction(directionValue), flipBitangent(flipValue) {
    }

    friend constexpr bool operator==(const ProceduralMeshTangent&,
                                     const ProceduralMeshTangent&) noexcept = default;

    // UV의 U가 늘어나는 방향(단위 벡터)이다.
    ROCKS_PROPERTY(Edit, Category = "Tangent", ScriptWritable)
    Vec3 direction{1.0f, 0.0f, 0.0f};
    ROCKS_PROPERTY(Edit, Category = "Tangent", ScriptWritable)
    bool flipBitangent = false;
};

} // namespace rocks
