#pragma once

#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMeshCards.h>
#include <MeshSource/MeshSourceTypes.h>

// 쿠킹 카드의 로드 검증이다(Docs/Design/Renderer 37.5e절). 위반은 손상(CorruptPackage)이다.
namespace rocks {

// cards의 상자와 카드 수, 카드마다의 방향·순서·크기를 본다. 카드가 없으면 정상이다.
//
// 사용 예:
//   MeshDiagnostic failure;
//   if (auto checked = ValidateStaticMeshCards(mesh.cards, &failure); !checked) {
//       Report(MeshIssueName(failure.issue), failure.index);   // index = 카드
//   }
//
// 오류: failure->code CorruptPackage, ErrorCode CorruptData, issue RenderCards, index = 카드 번호
// (상자·카드 수는 MeshNoIndex)다. 스레드: 읽기만 한다.
ROCKS_MESH_API Result<void> ValidateStaticMeshCards(const StaticMeshCards& cards,
                                                    MeshDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
