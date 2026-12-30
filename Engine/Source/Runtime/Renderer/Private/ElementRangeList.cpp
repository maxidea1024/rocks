#include <Renderer/ElementRangeList.h>

namespace rocks::render {

void MergeElementRanges(Array<ElementRange>& ranges) noexcept {
    ranges.Sort([](const ElementRange& left, const ElementRange& right) noexcept {
        return left.first < right.first;
    });
    usize kept = 0;
    for (usize index = 0; index < ranges.Size(); ++index) {
        const ElementRange range = ranges[index];
        if (range.count == 0) {
            continue;
        }

        if (kept != 0 && ranges[kept - 1].first + ranges[kept - 1].count >= range.first) {
            ElementRange& last = ranges[kept - 1];
            const uint32 end = range.first + range.count;
            last.count = end > last.first + last.count ? end - last.first : last.count;
            continue;
        }

        ranges[kept++] = range;
    }

    (void)ranges.TryResize(kept);
}

} // namespace rocks::render
