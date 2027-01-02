#include <EditorBackend/WorldEditing/ActorTypes.h>

#include <Meta/TypeSchema.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

namespace rocks::editor {

bool IsPlaceableActorType(const TypeLease& lease, HiddenActorTypes hidden) noexcept {
    if (lease.Kind() != TypeKind::Class || !lease.IsA(ObjectTypeIdOf<Actor>())) {
        return false;
    }

    const TypeSchema& schema = lease.Schema();
    if (HasFlag(schema.flags, TypeFlags::Abstract) ||
        HasFlag(schema.flags, TypeFlags::Deprecated)) {
        return false;
    }

    if (schema.editor == nullptr) {
        return true;
    }

    if (HasFlag(schema.editor->flags, TypeEditFlags::NotPlaceable)) {
        return false;
    }

    return hidden == HiddenActorTypes::Included ||
           !HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker);
}

} // namespace rocks::editor
