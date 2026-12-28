#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Render/TerrainCombinationKind.h>

namespace rocks {

class NamePool;

// 배치의 layer 이름과 weightmap 번호로 조합의 레시피 값을 만든다(Docs/Design/Terrain 14.7.1절).
// 이름이 빈 배치는 뺀다. Polyte면 구멍 layer도 뺀다. 오류: 텍스처 번호가 음수 InvalidArgument,
// NamePool::Acquire의 오류, 할당 실패.
Result<void> EncodeCombinationAllocations(Span<const TerrainWeightmapAllocation> allocations,
                                          NamePool& names, TerrainCombinationKind kind,
                                          String& out) noexcept;

} // namespace rocks
