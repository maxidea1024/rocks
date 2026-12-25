#pragma once

#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMeshPolyte.h>
#include <MeshSource/MeshSourceValidation.h>

// 쿠킹 Polyte 데이터의 로드 검증이다(Docs/Design/Polyte 3.1절).
namespace rocks {

// 수와 크기를 검사한다. bulk byte는 읽지 않는다: tables는 PolyteTablesView::Open이, page는
// PolytePageView::Open이 검사한다. sectionCount는 renderData LOD 0의 섹션 수다. 비어 있으면
// 성공이다.
//
// 오류: failure->code CorruptPackage, ErrorCode CorruptData, issue RenderPolyte, index = page 번호
// (page가 아니면 MeshNoIndex).
//
// 사용 예:
//   if (auto valid = ValidateStaticMeshPolyte(mesh.polyte, sections, &failure); !valid) {
//       return valid;
//   }
ROCKS_MESH_API Result<void> ValidateStaticMeshPolyte(const StaticMeshPolyte& polyte,
                                                     usize sectionCount,
                                                     MeshDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
