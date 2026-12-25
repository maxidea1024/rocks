#include "EqsEditorSelection.h"

#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::detail {

bool IsSelectedInEditor(World& world, ObjectHandle actor) noexcept {
    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr) {
        return false;
    }

    // 에디터는 PrimitiveComponent에만 표시한다. 그래서 component를 모두 본다.
    bool selected = false;
    (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            selected =
                selected || scene->GetEditorSelection(component) != EditorSelectionMark::None;
        }
    });
    return selected;
}

} // namespace rocks::detail
