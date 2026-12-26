#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

// 라이트맵을 공유하는 LOD 사이의 UV 대조다(Docs/Design/Ignis 4.1·14.8.4절 IGN009). UE는 LOD 0에서
// 만든 축소 LOD가 LOD 0 라이트맵을 같은 UV로 쓴다고 보고(CanLODsShareStaticLighting) 대조하지
// 않는다. Rocks는 축소가 UV를 크게 옮긴 경우를 경고로 알린다.
namespace rocks {

struct StaticMeshBuildResult;

// lodK의 라이트맵 UV가 lod0과 맞지 않는지다(참 = 불일치).
//
// lodK의 정점마다 lod0 표면에서 가장 가까운 점(같은 메시 지역 좌표)을 찾고, 그 점의 보간 UV(채널
// channel)와 정점 UV의 거리(UV 공간 유클리드 거리 × resolution = texel)를 잰다. UV 이음매나 모서리
// 위의 정점처럼 여러 면이 똑같이 가까우면 UV가 가장 가까운 면으로 잰다. 2 texel을 넘는
// 정점이 lodK 정점의 1%를 넘으면 참이다. 찾기는 lod0 삼각형의 균등 격자(셀 한 변 = lod0 경계 상자
// 대각선 / 64)를 가까운 셀부터 넓혀 가며 한다. 계산은 double이고 결과는 결정적이다.
//
// 예:
//   auto mismatch = CompareSharedLodLightmapUvs(lods[0], lods[1], channel, resolution);
//   if (mismatch && mismatch.Value()) { /* IGN009 경고(detail = LOD 번호) */ }
//
// 오류: resolution ≤ 0, channel이 어느 쪽의 UV 채널 수 밖, lod0 삼각형 없음은 InvalidArgument, 격자
// 할당 실패 OutOfMemory(lod0.indices의 allocator). lodK 정점이 없으면 거짓이다. 두 결과는 호출
// 동안만 읽는다.
ROCKS_MESHTOOLS_API Result<bool> CompareSharedLodLightmapUvs(const StaticMeshBuildResult& lod0,
                                                             const StaticMeshBuildResult& lodK,
                                                             uint32 channel,
                                                             int32 resolution) noexcept;

} // namespace rocks
