#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>
#include <MeshSource/MeshSourceTypes.h>

// 쿠킹 거리장의 로드 검증이다(Docs/Design/Renderer 37.5a절). 위반은 손상(CorruptPackage)이다.
namespace rocks {

// field의 상자·mip 수·칸 수·크기를 본다(bulk byte는 읽지 않는다). 빈 거리장은 정상이다. mip k의 칸
// 수는 mip 0의 칸 수를 2^k로 나눠 올린 값이어야 한다.
//
// 사용 예:
//   MeshDiagnostic failure;
//   if (auto checked = ValidateStaticMeshDistanceField(mesh.distanceField, &failure); !checked) {
//       Report(MeshIssueName(failure.issue), failure.index);   // index = mip
//   }
//
// 오류: failure->code CorruptPackage, ErrorCode CorruptData, issue RenderDistanceField, index =
// mip 번호(상자·mip 수는 MeshNoIndex)다. 스레드: 읽기만 한다.
ROCKS_MESH_API Result<void>
ValidateStaticMeshDistanceField(const StaticMeshDistanceField& field,
                                MeshDiagnostic* failure = nullptr) noexcept;

// mip의 indirection 표를 본다: 크기가 mip과 맞고, 빈 칸이 아닌 값은 칸 순서대로 0, 1, 2…이며 그
// 수가 brickCount다. data는 mip.data의 byte 전체다. 먼저 ValidateStaticMeshDistanceField를 통과한
// mip이어야 한다. 오류는 위와 같고 count = 처음 틀린 칸 번호다.
ROCKS_MESH_API Result<void>
ValidateMeshDistanceFieldMipData(const StaticMeshDistanceFieldMip& mip, uint32 mipIndex,
                                 Span<const uint8> data,
                                 MeshDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
