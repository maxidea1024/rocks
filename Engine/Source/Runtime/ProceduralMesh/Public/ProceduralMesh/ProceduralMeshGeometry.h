#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <ProceduralMesh/ProceduralMeshTangent.h>

namespace rocks {

// 도형 함수(ProceduralShapes.h)의 출력이다. 함수가 채우지 않는 배열은 비어 있다. 빈 배열은 그대로
// ProceduralMeshStreams에 넣으면 "없음"이 된다.
struct ProceduralMeshGeometry {
    explicit ProceduralMeshGeometry(Allocator& allocator) noexcept
        : positions(allocator), indices(allocator), normals(allocator), uvs(allocator),
          uv1s(allocator), tangents(allocator) {
    }

    Array<Vec3> positions;
    Array<uint32> indices;
    Array<Vec3> normals;
    Array<Vec2> uvs;
    Array<Vec2> uv1s;
    Array<ProceduralMeshTangent> tangents;
};

} // namespace rocks
