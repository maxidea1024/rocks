#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMeshAreaSampling.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>

// 정적 메시 쿠킹 LOD의 면적 가중 표본 표 만들기다(Docs/Design/Plume/09-DataPorts/
// 09.20.8-Pu8g3SampleTables.ko.md, UE FStaticMeshLODResources의 AreaWeightedSectionSamplers·
// AreaWeightedSampler 초기화 — StaticMesh.cpp).
namespace rocks {

// 쿠킹 LOD 하나(lod)와 그 data byte 전체(data — ValidateStaticMeshIndices를 통과한 것)로 표를
// 만들어 out을 바꾼다. 섹션마다 삼각형 넓이 |(p1 − p0) × (p2 − p0)| / 2(float 위치)로 삼각형 표를,
// 그 표들의 합으로 섹션 표를 만든다(math::WeightedAliasTable — UE와 같은 값). 섹션이 없으면 표가
// 없다(out이 빈다). scratch는 위치·index·넓이 임시 배열의 할당기다. out의 배열은 out 자신의
// 할당기를 쓴다.
//
// 사용 예(쿠킹이 렌더 LOD를 채울 때 — 플래그가 참이고 장치 있는 프로파일):
//   if (auto built = BuildStaticMeshAreaSampling(lod, bytes, scratch, lod.areaWeightedSampling);
//       !built) {
//       return built;
//   }
//
// 오류: 넓이나 넓이 합이 float 범위를 넘음(위치가 너무 큼) InvalidArgument, 할당 실패 OutOfMemory.
// 실패하면 out은 빈 표다.
// 스레드: 인자만 쓴다.
ROCKS_MESHTOOLS_API Result<void> BuildStaticMeshAreaSampling(const StaticMeshRenderLod& lod,
                                                             Span<const uint8> data,
                                                             Allocator& scratch,
                                                             StaticMeshAreaSampling& out) noexcept;

} // namespace rocks
