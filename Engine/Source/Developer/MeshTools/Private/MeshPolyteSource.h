#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteDag.h>

// 메시 빌드 결과를 Polyte 계층의 입력으로 바꾼다(Docs/Design/Polyte 2.4절).
namespace rocks::mesh_cook {

// 빌드 결과에 그대로 없어 옮겨 둔 배열이다.
struct PolyteSourceArrays {
    explicit PolyteSourceArrays(Allocator& allocator) noexcept
        : colors(allocator), sections(allocator) {
    }

    Array<Vec4> colors;
    // 삼각형마다의 섹션 번호다.
    Array<uint16> sections;
};

// 섹션의 수와 삼각형 구간이 계층의 입력으로 쓸 수 있는지다.
bool HasPolyteSections(const StaticMeshBuildResult& mesh) noexcept;

// 정점 색과 삼각형마다의 섹션 번호를 채운다. sectionNumbers가 비지 않으면 mesh의 섹션 번호를 그
// 표로 바꾼다(조립 메시의 부품). 계약: HasPolyteSections(mesh). 오류: 할당 실패.
Result<void> FillPolyteSource(const StaticMeshBuildResult& mesh, Span<const uint32> sectionNumbers,
                              PolyteSourceArrays& out) noexcept;

// mesh와 source의 배열을 가리키는 입력이다. 본의 영향은 비운다. 둘 다 결과보다 오래 살아야 한다.
PolyteSourceVertices PolyteVerticesOf(const StaticMeshBuildResult& mesh,
                                      const PolyteSourceArrays& source) noexcept;

} // namespace rocks::mesh_cook
