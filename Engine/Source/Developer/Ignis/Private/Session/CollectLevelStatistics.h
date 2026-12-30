#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Ignis/BakedLightmapAtlas.h>
#include <Ignis/BakedLightmapEntry.h>
#include <Ignis/LightBakeLevelStatistics.h>

namespace rocks {

struct BakeExtractResult;
struct BakedVolumeParts;

namespace ignis {

struct BakeResultFile;

} // namespace ignis

} // namespace rocks

namespace rocks::bake_session {

// 결과를 넣을 Level마다의 통계를 out에 더한다(BakeExtractResult::publishLevels 순서). entries와
// result.allocations의 길이가 장면의 할당 수와 다르거나(계산이 끝나지 않았다) 구운 것이 없으면
// 아무것도 더하지 않는다. 실패: OutOfMemory.
Result<void> CollectLevelStatistics(const BakeExtractResult& extracted,
                                    const ignis::BakeResultFile& result,
                                    Span<const BakedLightmapAtlas> atlases,
                                    Span<const BakedLightmapEntry> entries,
                                    const BakedVolumeParts& volume,
                                    Array<LightBakeLevelStatistics>& out) noexcept;

} // namespace rocks::bake_session
