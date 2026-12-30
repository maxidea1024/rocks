#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <ProceduralMesh/ProceduralMeshTangent.h>

namespace rocks {

// 구간을 만들거나 갱신할 때 넘기는 정점 배열의 묶음이다(UE CreateMeshSection·UpdateMeshSection의
// 배열 인자). 빌린 범위이므로 호출이 끝날 때까지 살아 있어야 한다. 비어 있는 배열은 "없음"이다.
//
// 사용 예:
//   ProceduralMeshStreams streams;
//   streams.positions = positions.View();
//   streams.uvs[0] = uvs.View();
struct ProceduralMeshStreams {
    static constexpr usize UvChannelCount = 4;

    Span<const Vec3> positions;
    Span<const Vec3> normals;
    Span<const Vec2> uvs[UvChannelCount];
    Span<const Color> colors;
    Span<const ProceduralMeshTangent> tangents;
};

} // namespace rocks
