#include <EditorBackend/WorldEditing/ActorListing.h>

#include <World/Actor.generated.h>
#include <World/Component.generated.h>

namespace rocks::editor {

Result<bool> IsListedInEditor(World& world, ObjectHandle object) noexcept {
    ObjectHandle actor = object;
    auto owner = world.With<Component>(
        object, [](Component& component) noexcept { return component.GetOwner(); });
    if (owner) {
        actor = owner.Value();
    } else if (owner.Error() != ErrorCode::TypeMismatch) {
        return Result<bool>::Failure(owner.Error());
    }

    auto listed =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.IsListedInOutliner(); });
    if (!listed && listed.Error() == ErrorCode::TypeMismatch) {
        return Result<bool>::Success(true);
    }

    return listed;
}

} // namespace rocks::editor
