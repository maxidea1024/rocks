#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteFallback.h>

// Polyte가 만든 메시를 메시 빌드 결과로 옮긴다(Docs/Design/Polyte 3.5절).
namespace rocks::mesh_cook {

// built의 정점과 삼각형을 out으로 옮기고 마무리한다. sections는 원본의 섹션이고(머티리얼과 그림자만
// 본다) 결과의 섹션은 그 수와 차례가 같다: 삼각형이 모두 없어진 섹션은 0개로 남는다. built에
// tangent가 없으면 다시 구하면서 정점을 나눌 수 있다. sources가 있으면 결과의 정점마다 built의 정점
// 번호를 적는다. 계약: out과 sources는 비어 있다. 오류: 할당 실패.
Result<void> TakePolyteMesh(const PolyteFallbackMesh& built, Span<const MeshBuildSection> sections,
                            Allocator& scratch, StaticMeshBuildResult& out,
                            Array<uint32>* sources = nullptr) noexcept;

} // namespace rocks::mesh_cook
