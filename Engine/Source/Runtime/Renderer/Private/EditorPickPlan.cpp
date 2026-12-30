#include <Renderer/EditorPickPlan.h>

#include <RenderData/SceneChangeList.h>
#include <Shared/EditorPickLayout.h>

// 선택 코드(Docs/Design/Renderer 49.5절 SP-RN2b — HLSL EditorPickCommon.rsh EditorSelectionCode와
// 같은 식)다.
namespace rocks::render {

static_assert(RenderInstanceEditorOutlineCount ==
                  EditorSelectionUniqueIds - EditorSelectionReservedIds,
              "every outline number must get its own selection code");

uint32 EditorSelectionCode(uint32 outline, bool selected, bool subdued) noexcept {
    if (subdued) {
        return (EditorSelectionColorSubdued << EditorSelectionColorShift) |
               (outline % EditorSelectionUniqueIds);
    }

    if (selected) {
        return (EditorSelectionColorSelected << EditorSelectionColorShift) |
               (outline % (EditorSelectionUniqueIds - EditorSelectionReservedIds) +
                EditorSelectionReservedIds);
    }

    return 0;
}

} // namespace rocks::render
