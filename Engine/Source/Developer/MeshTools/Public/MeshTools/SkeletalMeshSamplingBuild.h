#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

// 스킨 메시 쿠킹 표본 표·영역 만들기다(Docs/Design/Plume/09-DataPorts/
// 09.21.7-Pu8g4Foundation.ko.md, UE FSkeletalMeshSamplingInfo::BuildWholeMesh·BuildRegions).
namespace rocks {

struct ClothingData;

// mesh의 편집 값(원본 LOD flag·표본 영역·뼈·머티리얼 슬롯)과 쿠킹 LOD byte로 renderData의 LOD 전체
// 면적 표(lods[i].areaWeightedSampling)와 영역(samplingRegions — 메시 영역과 같은 차례·같은 수)을
// 채운다.
//
// - sourceLods[i]는 쿠킹 LOD i의 원본 LOD 번호, lodBytes[i]는 그 LOD byte 전체다(둘 다
//   renderData.lods와 같은 길이 — 장치 있는 프로파일).
// - clothing은 renderData의 천 섹션이 가리키는 쿠킹 천 값이다(창 열기 검증 — null 없음).
// - 영역 LOD를 찾지 못하면(원본 LOD 수 이상·−1이 아닌 음수) 그 영역은 lod −1·빈 값이고, 메시 뼈가
//   아닌 뼈 필터는 무시한다. 어느 쪽이든 warnedRegions에 그 영역 번호를 한 번 더한다(쿠킹 경고
//   InvalidSetting — UE는 조용히 건너뛴다). 경고는 LOD 창과 상관없다(렌더 LOD가 없거나 고른 LOD에
//   byte·정점이 없어도 낸다).
// - 넓이는 bind 위치 |(p1 − p0) × (p2 − p0)| / 2(float)다. 영역 정점 유효는 무게가 0보다 큰 영향
//   칸의 뼈가 포함·제외 아님인 것이다(UE는 무게 0 칸도 본다 — Plume PUD368 (a)).
// - mesh의 뼈 계층은 검증한 것(부모가 앞 — ValidateBoneHierarchy)이어야 자식 필터가 맞다. 범위 밖
//   부모는 밖을 읽지 않고 거기서 조상 찾기를 멈춘다.
// - 쓸 LOD 창은 LOD마다 한 번 연다(Open의 렌더 데이터 검증도 LOD마다 한 번).
// - scratch는 임시 배열의 할당기다. renderData 배열은 자기 할당기를 쓴다.
//
// 사용 예(쿠킹 처리기가 LOD byte를 채운 뒤):
//   if (auto built = BuildSkeletalMeshSampling(mesh, sourceLods, lodBytes, clothing, scratch,
//                                              mesh.renderData, warnedRegions);
//       !built) {
//       return built;
//   }
//
// 오류: 넓이나 넓이 합이 float 범위를 넘음 InvalidArgument, LOD 창 열기 실패(CorruptData 등), 할당
// 실패 OutOfMemory. 실패하면 표와 영역은 빈다. 스레드: 인자만 쓴다.
ROCKS_MESHTOOLS_API Result<void> BuildSkeletalMeshSampling(
    const SkeletalMesh& mesh, Span<const uint32> sourceLods, Span<const Span<const uint8>> lodBytes,
    Span<const ClothingData* const> clothing, Allocator& scratch,
    SkeletalMeshRenderData& renderData, Array<uint32>& warnedRegions) noexcept;

} // namespace rocks
