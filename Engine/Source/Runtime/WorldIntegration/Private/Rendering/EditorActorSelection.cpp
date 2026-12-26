#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/EditorActorSelection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

bool IsActorSelectedInEditor(World& world, ObjectHandle actor) noexcept {
    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr) {
        return false;
    }

    bool selected = false;
    (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            selected =
                selected || scene->GetEditorSelection(component) != EditorSelectionMark::None;
        }
    });
    return selected;
}

} // namespace rocks
