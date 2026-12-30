#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteFallback.h>

// Polyte가 만든 메시를 메시 빌드 결과로 옮긴다(Docs/Design/Polyte 3.5절).
namespace rocks::mesh_cook {

// built의 정점과 삼각형을 out으로 옮기고 마무리한다. sections는 원본의 섹션이고(머티리얼과 그림자만
// 본다) 결과의 섹션은 그 수와 차례가 같다: 삼각형이 모두 없어진 섹션은 0개로 남는다. built에
// tangent가 없으면 다시 구한다. 계약: out은 비어 있다. 오류: 할당 실패.
Result<void> TakePolyteMesh(const PolyteFallbackMesh& built, Span<const MeshBuildSection> sections,
                            Allocator& scratch, StaticMeshBuildResult& out) noexcept;

} // namespace rocks::mesh_cook
