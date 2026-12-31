#include "AgentTypes.h"

#include <Core/Containers/Array.h>
#include <Meta/EditorMetadata.h>

namespace rocks::editor {

StringView AgentTypeName(const TypeLease& type) noexcept {
    const TypeSchema& schema = type.Schema();
    const Span<const char> name = schema.toolName.IsEmpty() ? schema.name : schema.toolName;
    return StringView(name.Data(), name.Size());
}

bool IsAgentCreatable(const TypeLease& type, TypeId base) noexcept {
    if (type.Kind() != TypeKind::Class || !type.IsA(base)) {
        return false;
    }

    const TypeSchema& schema = type.Schema();
    if (HasFlag(schema.flags, TypeFlags::Abstract) ||
        HasFlag(schema.flags, TypeFlags::Deprecated)) {
        return false;
    }

    return schema.editor == nullptr ||
           (!HasFlag(schema.editor->flags, TypeEditFlags::NotPlaceable) &&
            !HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker));
}

usize WriteAgentTypes(TypeRegistry& types, TypeId base, StringView text, usize limit,
                      StringBuilderBase& out) noexcept {
    Array<TypeVersionEntry> entries(out.GetAllocator());
    if (!types.ListTypeVersions(entries)) {
        return 0;
    }

    usize written = 0;
    usize left = 0;
    for (const TypeVersionEntry& entry : entries) {
        if (entry.kind != TypeKind::Class) {
            continue;
        }

        const auto type = types.Acquire(entry.type);
        if (!type || !IsAgentCreatable(type.Value(), base)) {
            continue;
        }

        const StringView name = AgentTypeName(type.Value());
        if (!text.IsEmpty() && !name.Contains(text)) {
            continue;
        }

        if (written == limit) {
            ++left;
            continue;
        }

        static_cast<void>(out.TryAppendFormat("{}{}", written == 0 ? "" : ", ", name));
        ++written;
    }

    if (left != 0) {
        static_cast<void>(out.TryAppendFormat(" +{} more", left));
    }

    return written;
}

} // namespace rocks::editor
