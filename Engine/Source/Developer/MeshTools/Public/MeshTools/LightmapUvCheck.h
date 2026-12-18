#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

// 라이트맵 UV 검사기다(Docs/Design/Ignis 5.6절·14.7.4절, UE CheckLODLightMapUVs —
// StaticMesh.cpp:9935–10000).
namespace rocks {

struct StaticMeshBuildResult;

// 검사 결과 상태다(UE UVCheckResult와 같은 뜻).
enum class LightmapUvCheckStatus : uint8 {
    // 겹침·범위 밖이 없다.
    Ok,
    // 겹치거나 범위 밖인 삼각형이 있다.
    Bad,
    // 검사 채널이 빌드 결과의 채널 수 밖이다.
    Missing,
    // 삼각형이 없다.
    NoTriangles
};

// 한 LOD의 라이트맵 UV 검사 결과다.
// - overlapCount: 겹친 삼각형 수다. 겹친 쌍마다 2를 더한다(UE와 같다 — 진단 문구의 "겹친 삼각형
//   수"가 이 값이다).
// - outOfBoundsCount: UV 성분 하나라도 [−0.001, 1.001] 밖인 삼각형 수다.
// - triangleCount: LOD의 삼각형 수다.
// Missing·NoTriangles면 두 수는 0이다.
struct LightmapUvCheck {
    LightmapUvCheckStatus status = LightmapUvCheckStatus::Ok;
    uint32 overlapCount = 0;
    uint32 outOfBoundsCount = 0;
    uint32 triangleCount = 0;
};

// 빌드 결과 lod의 UV 채널 channel을 검사한다. 굽기가 읽는 채널(제약을 적용한
// lightMapCoordinateIndex)을 넘긴다. 판정은 UE 식 그대로다.
// - 삼각형이 0이면 NoTriangles, channel ≥ texCoordChannels면 Missing이다(이 순서).
// - 겹침: 아직 표시되지 않은 두 삼각형마다 한쪽 UV 무게중심이 다른 쪽 안이면 겹침 수를 2 늘리고 둘
//   다 표시한다. 안쪽 판정은 변마다 두 외적의 곱 ≥ 0.001이다(UV⁴ 단위 — 아주 작은 삼각형의 겹침은
//   잡지 못한다, UE와 같다). 계산은 double이다.
// - O(n²)이다(UE와 같다). 결과 캐시는 부르는 쪽(굽기 장면 추출)이 한다.
//
// 예:
//   auto checked = CheckLightmapUvs(built, static_cast<uint32>(mesh.lightMapCoordinateIndex));
//   if (checked && checked.Value().status == LightmapUvCheckStatus::Bad) {
//       // IGN003 경고(겹침 수·범위 밖 수)
//   }
//
// 오류: 표시 배열 할당 실패(lod.indices의 allocator). lod는 호출 동안만 읽는다.
ROCKS_MESHTOOLS_API Result<LightmapUvCheck> CheckLightmapUvs(const StaticMeshBuildResult& lod,
                                                             uint32 channel) noexcept;

} // namespace rocks
