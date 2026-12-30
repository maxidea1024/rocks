#pragma once

#include <Core/Math/Vector3.h>
#include <IgnisCore/Lightmap/GatheredLightmapSample.h>

namespace rocks::ignis {

// 방향 direction에서 오는 가중 휘도(휘도 / pdf) 하나를 더한다(Docs/Design/Ignis 14.10.10절 — UE
// LightingSystem.inl FGatheredLightSample::AddIncomingRadiance). 조도에 / π를 넣지 않는다(인코딩이
// 한다). 표면 아래(cosine < 0)에서 오는 빛은 더하지 않는다.
//
// 인자: direction은 SH에 넣을 world 단위 벡터, cosine은 direction과 shading 법선의 내적이다.
//
// 예(위에서 휘도 1이 pdf 1/2π로 온 표본):
//   AddBakeRadiance(sum, Vec3(0, 0, 1), 1.0f, Vec3(6.2832f, 6.2832f, 6.2832f));
ROCKS_IGNISCORE_API void AddBakeRadiance(GatheredLightmapSample& sum, const Vec3& direction,
                                         float cosine, const Vec3& weightedRadiance) noexcept;

// 빛의 양으로 쓸 수 있는 값인지다: 성분마다 유한한 0 이상이다.
ROCKS_IGNISCORE_API bool IsBakeRadiance(const Vec3& value) noexcept;

// value의 모든 칸을 sum에 더한다.
ROCKS_IGNISCORE_API void AddBakeSample(GatheredLightmapSample& sum,
                                       const GatheredLightmapSample& value) noexcept;

} // namespace rocks::ignis
