#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>

// 공급이 읽는 메시 정점 값이다(Docs/Design/Ignis 14.9.3절 — 굽기 LOD 메시 빌드 결과
// StaticMeshBuildResult에서 빌린다). 배열은 평가 작업보다 오래 살아야 한다.
namespace rocks::bake_material {

struct BakeSupplyMesh {
    // 삼각형 목록이다(삼각형 t의 꼭짓점 = indices[t × 3 + 0..2]).
    Span<const uint32> indices;
    // 정점마다 local 값이다. 길이는 모두 정점 수다.
    Span<const Vec3> positions;
    Span<const Vec3> normals;
    Span<const Vec3> tangents;
    // 쌍법선 부호다(쌍법선 = cross(법선, 접선) × 부호).
    Span<const float> binormalSigns;
    // UV 채널 c의 정점 v는 texCoords[c × 정점 수 + v]다. 채널이 없으면 UV는 (0, 0)이다.
    uint32 texCoordChannels = 0;
    Span<const Vec2> texCoords;
    // 선형 정점 색이다(비면 흰색).
    Span<const Vec4> colors;
    // 라이트맵 UV 채널이다. 격자 묶음은 texCoordChannels보다 작아야 한다. 정점 묶음에서 크면
    // 마지막 채널을 읽는다(UE BindLightMapVertexBuffer와 같다).
    uint32 lightmapChannel = 0;

    uint32 VertexCount() const noexcept {
        return static_cast<uint32>(positions.Size());
    }
};

} // namespace rocks::bake_material
