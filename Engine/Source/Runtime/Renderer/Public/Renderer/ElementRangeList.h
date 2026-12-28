#pragma once

#include <Core/Containers/Array.h>
#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

// 구간을 first 순으로 정렬하고 겹치거나 닿은 것을 합친다. 할당하지 않는다. 길이 0인 구간은 뺀다.
//
// 사용 예(올릴 구간 만들기):
//   (void)ranges.TryPushBack(ElementRange{row, 1});
//   MergeElementRanges(ranges);
//   for (const ElementRange& range : ranges) { ... UpdateBuffer 한 번 ... }
ROCKS_RENDERER_API void MergeElementRanges(Array<ElementRange>& ranges) noexcept;

} // namespace rocks::render
