#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkeletalMeshPerPolySource.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>

// 스킨 메시 per-poly 충돌 원천 함수다(Docs/Design/PhysicsModule 9.9.1절 PH9e2a).
//
// 사용 예(로드):
//   // 먼저 배치(구간·형식·섹션)와 bulk 값을 본다
//   if (!ValidateSkeletalMeshRenderData(mesh.renderData, boneCount, mesh.clothing) ||
//       !ValidateSkinnedRenderLodBulk(lod, 0, mesh.clothing, bytes)) { return; }
//   SkeletalMeshPerPolySource source(allocator);
//   if (auto read = ExtractSkeletalMeshPerPolySource(lod, bytes, source); !read) { ... }
namespace rocks {

// 검증한 LOD byte(ValidateSkeletalMeshRenderData와 ValidateSkinnedRenderLodBulk 통과 — 구간·형식·
// index 범위·영향 번호·가중치 합)에서 per-poly 원천을 꺼낸다(UE GetPhysicsTriMeshData — 위치 전부,
// 모든 섹션의 삼각형, 섹션 머티리얼 번호, bFlipNormals). 영향 번호는 LOD bone map으로 메시 뼈
// 번호로 풀고, 가중치는 형식 합(UByte4Unorm 255, UShort4Unorm 65535)으로 나눈다. data가 빈 LOD(장치
// 없는 프로파일)는 넣지 않는다(호출자가 미룸으로 다룬다). out을 비우고 채운다.
//
// 오류: 빈 data·크기가 lod.data.rawBytes와 다름(InvalidArgument), 슬롯 번호가 uint16
// 밖(CorruptData), 할당 실패(out은 채우던 중일 수 있다 — 버린다).
ROCKS_MESH_API Result<void>
ExtractSkeletalMeshPerPolySource(const SkinnedRenderLod& lod, Span<const uint8> data,
                                 SkeletalMeshPerPolySource& out) noexcept;

} // namespace rocks
