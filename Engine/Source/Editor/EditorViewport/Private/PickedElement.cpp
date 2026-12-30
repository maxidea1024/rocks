#include <EditorViewport/PickedElement.h>

#include <RenderData/EditorPicking.h>

namespace rocks::editor {

uint32 NearestPickedElement(const render::EditorPickResult& result, IntVec2 point) noexcept {
    const IntVec2 at = point - result.origin;
    uint32 found = 0;
    int64 nearest = 0;
    for (usize cell = 0; cell < result.elements.Size(); ++cell) {
        const uint32 element = result.elements[cell];
        if (element == 0) {
            continue;
        }

        const int64 x = static_cast<int64>(cell % static_cast<usize>(result.size.x)) - at.x;
        const int64 y = static_cast<int64>(cell / static_cast<usize>(result.size.x)) - at.y;
        const int64 distance = x * x + y * y;
        if (found == 0 || distance < nearest) {
            found = element;
            nearest = distance;
        }
    }

    return found;
}

} // namespace rocks::editor
