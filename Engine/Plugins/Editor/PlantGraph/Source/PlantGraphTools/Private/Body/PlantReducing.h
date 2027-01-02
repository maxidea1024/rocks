#pragma once

#include "PlantDetailValues.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::plant {

// 메시에서 뺄 점을 정한다(Docs/Design/Foliage 17.6절 — UE PerformPathSimplification). 뺀 점은
// removed가 참이고, 뼈대에는 남아 앞뒤로 남은 점을 잇는 직선 위로 옮겨진다. 가지의 처음과 끝, 다른
// 가지가 붙은 점은 빠지지 않는다. 오류: 할당 실패.
Result<void> ReducePlantPoints(const PlantMeshDetailSettings& settings,
                               const PlantDetailValues& values, const PlantSkeletonTree& tree,
                               Span<const float> baseRadii, PlantSkeleton& skeleton,
                               Array<bool>& removed) noexcept;

} // namespace rocks::plant
