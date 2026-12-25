#include <Renderer/DirtyElementList.h>

namespace rocks::render {

Result<void> DirtyElementList::BuildRanges(uint32 elementCount) noexcept {
    ranges_.Clear();
    elements_.Sort();
    usize kept = 0;
    for (usize index = 0; index < elements_.Size(); ++index) {
        const uint32 element = elements_[index];
        if (element >= elementCount || (kept != 0 && elements_[kept - 1] == element)) {
            continue;
        }

        elements_[kept++] = element;
        if (!ranges_.IsEmpty() && ranges_.Last().first + ranges_.Last().count == element) {
            ++ranges_.Last().count;
        } else if (auto pushed = ranges_.TryPushBack(ElementRange{element, 1}); !pushed) {
            return pushed;
        }
    }

    return elements_.TryResize(kept);
}

} // namespace rocks::render
