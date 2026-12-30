#include <EditorBackend/WorldEditing/ComponentTypes.h>

#include <Meta/TypeSchema.h>
#include <World/Component.generated.h>
#include <World/Component.h>

namespace rocks::editor {

bool IsAddableComponentType(const TypeLease& lease) noexcept {
    if (lease.Kind() != TypeKind::Class || !lease.IsA(ObjectTypeIdOf<Component>())) {
        return false;
    }

    const TypeSchema& schema = lease.Schema();
    if (HasFlag(schema.flags, TypeFlags::Abstract) ||
        HasFlag(schema.flags, TypeFlags::Deprecated)) {
        return false;
    }

    return schema.editor == nullptr ||
           (!HasFlag(schema.editor->flags, TypeEditFlags::NotPlaceable) &&
            !HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker));
}

} // namespace rocks::editor
