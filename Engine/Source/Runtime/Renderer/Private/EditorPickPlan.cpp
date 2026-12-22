#include <Renderer/EditorPickPlan.h>

#include <Shared/EditorPickLayout.h>

// 선택 코드(Docs/Design/Renderer 49.5절 SP-RN2b — HLSL EditorPickCommon.rsh EditorSelectionCode와
// 같은 식)다.
namespace rocks::render {

uint32 EditorSelectionCode(uint32 gpuRow, bool selected, bool subdued) noexcept {
    if (subdued) {
        return (EditorSelectionColorSubdued << EditorSelectionColorShift) |
               (gpuRow % EditorSelectionUniqueIds);
    }

    if (selected) {
        return (EditorSelectionColorSelected << EditorSelectionColorShift) |
               (gpuRow % (EditorSelectionUniqueIds - EditorSelectionReservedIds) +
                EditorSelectionReservedIds);
    }

    return 0;
}

} // namespace rocks::render
