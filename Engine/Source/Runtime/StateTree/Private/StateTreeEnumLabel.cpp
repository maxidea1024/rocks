#include "StateTreeEnumLabel.h"

#include <Core/Text/StringBuilder.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks {

String StateTreeEnumLabel(TypeRegistry& types, Allocator& allocator, const Guid& type) noexcept {
    String label(allocator);
    if (type == Guid{}) {
        static_cast<void>(label.TryAssign("none"));
        return label;
    }

    if (const auto lease = types.AcquireValueType(type, TypeKind::Enum)) {
        static_cast<void>(label.TryAssign(lease.Value().Name()));
        return label;
    }

    if (auto text = TryFormat(allocator, "{}", type)) {
        label = Move(text.Value());
    }

    return label;
}

} // namespace rocks
