#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshTools/SkinnedMeshBuilder.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteDag.h>

// 메시 빌드 결과를 Polyte 계층의 입력으로 바꾼다(Docs/Design/Polyte 2.4절).
namespace rocks::mesh_cook {

// 빌드 결과에 그대로 없어 옮겨 둔 배열이다.
struct PolyteSourceArrays {
    explicit PolyteSourceArrays(Allocator& allocator) noexcept
        : positions(allocator), colors(allocator), sections(allocator) {
    }

    // 거의 같은 자리의 정점을 한 자리로 모은 위치다.
    Array<Vec3> positions;
    Array<Vec4> colors;
    // 삼각형마다의 섹션 번호다.
    Array<uint16> sections;
};

// 섹션의 수와 삼각형 구간이 계층의 입력으로 쓸 수 있는지다.
bool HasPolyteSections(const StaticMeshBuildResult& mesh) noexcept;

// 위치, 정점 색, 삼각형마다의 섹션 번호를 채운다. 위치는 MeshPointsSameThreshold 안에 있는 것을
// 하나로 모은다. 계층은 위치가 똑같은 정점만 붙은 것으로 보기 때문이다. sectionNumbers가 비지
// 않으면 mesh의 섹션 번호를 그 표로 바꾼다(조립 메시의 부품). 계약: HasPolyteSections(mesh). 오류:
// 할당 실패.
ROCKS_MESHTOOLS_API Result<void> FillPolyteSource(const StaticMeshBuildResult& mesh,
                                                  Span<const uint32> sectionNumbers,
                                                  PolyteSourceArrays& out) noexcept;

// mesh와 source의 배열을 가리키는 입력이다. 본의 영향은 비운다. 둘 다 결과보다 오래 살아야 한다.
ROCKS_MESHTOOLS_API PolyteSourceVertices
PolyteVerticesOf(const StaticMeshBuildResult& mesh, const PolyteSourceArrays& source) noexcept;

// 본의 영향을 본 번호와 가중치로 나눈 것이다. 정적 메시는 비어 있다.
struct PolyteSkinArrays {
    explicit PolyteSkinArrays(Allocator& allocator) noexcept
        : bones(allocator), weights(allocator) {
    }

    uint32 influencesPerVertex = 0;
    uint32 boneCount = 0;
    Array<uint16> bones;
    Array<uint16> weights;
};

// 스킨 메시의 영향을 옮긴다. 본 번호는 boneMap 안의 자리다. 계약: out은 비어 있다. 오류: 할당 실패.
Result<void> FillPolyteSkin(const SkinnedMeshBuildResult& mesh, PolyteSkinArrays& out) noexcept;

// out의 영향이 skin의 배열을 가리키게 한다.
void SetPolyteSkin(const PolyteSkinArrays& skin, PolyteSourceVertices& out) noexcept;

} // namespace rocks::mesh_cook
