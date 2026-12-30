#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

struct StaticMeshRenderLod;

} // namespace rocks

namespace rocks::editor {

// 정점 둘을 잇는 변이다. 번호는 a < b다.
struct MeshEdge {
    uint32 a = 0;
    uint32 b = 0;

    friend constexpr bool operator==(const MeshEdge&, const MeshEdge&) noexcept = default;
};

// 같은 머티리얼 슬롯을 쓰는 삼각형 구간이다. triangle은 삼각형 번호다.
struct MeshDrawSection {
    uint32 material = 0;
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
};

// 쿠킹 LOD 하나를 viewport가 그리고 고르게 푼 사본이다(Docs/Design/MeshEditor 16.6절 2). 값은 메시
// 공간이고 cm다. 정점 배열 넷은 길이가 같고, triangles는 정점 번호 셋씩이다.
//
// 사용 예:
//   MeshDrawGeometry geometry(allocator);
//   if (auto read = DecodeMeshDrawGeometry(lod, 0, bytes, geometry); !read) { return read; }
//   for (const Vec2& uv : geometry.Uvs(0)) { ... }
struct MeshDrawGeometry {
    explicit MeshDrawGeometry(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), tangents(allocator), binormals(allocator),
          uvs(allocator), triangles(allocator), sections(allocator) {
    }

    // 채널 channel의 정점마다의 UV다. 없는 채널이면 비어 있다.
    Span<const Vec2> Uvs(uint32 channel) const noexcept;
    void Clear() noexcept;

    Array<Vec3> positions;
    Array<Vec3> normals;
    Array<Vec3> tangents;
    Array<Vec3> binormals;
    // 채널 0의 정점 모두, 채널 1의 정점 모두, … 차례다.
    Array<Vec2> uvs;
    uint32 uvChannels = 0;
    Array<uint32> triangles;
    Array<MeshDrawSection> sections;
};

// lod의 덩어리 data를 out에 푼다(앞 내용은 버린다). lodIndex는 진단에 쓰는 번호다. lod는
// ValidateStaticMeshRenderData를 통과한 것이어야 한다. 오류: index가 정점 밖이거나 섹션이 index
// 밖이면 CorruptData, 할당 실패. 실패하면 out은 빈다.
Result<void> DecodeMeshDrawGeometry(const StaticMeshRenderLod& lod, uint32 lodIndex,
                                    Span<const uint8> data, MeshDrawGeometry& out) noexcept;

// 삼각형들의 변을 겹치지 않게 모은다. 번호가 작은 차례다. 두 끝이 같은 변은 뺀다. 오류: 할당
// 실패(out은 빈다).
Result<void> CollectMeshEdges(Span<const uint32> triangles, Array<MeshEdge>& out) noexcept;

} // namespace rocks::editor
