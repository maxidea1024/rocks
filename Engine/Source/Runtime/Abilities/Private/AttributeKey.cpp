#include "AttributeFields.h"

#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeValue.generated.h>

namespace rocks {

namespace detail {

bool IsAttributeField(const FieldSchema& field) noexcept {
    return field.kind == FieldKind::Value && field.value.kind == ValueKind::Struct &&
           field.value.type == TypeIdOf<AttributeValue>();
}

StringView AttributeFieldName(const FieldSchema& field) noexcept {
    const Span<const char> name = field.toolName.Size() != 0 ? field.toolName : field.name;
    return StringView(name.Data(), name.Size());
}

} // namespace detail

AttributeKey AttributeKey::Find(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (detail::IsAttributeField(field) &&
            EqualsIgnoringAsciiCase(detail::AttributeFieldName(field), name)) {
            return AttributeKey{field.id};
        }
    }

    return {};
}

StringView AttributeKey::NameOf(const FieldSchema& field) noexcept {
    return detail::IsAttributeField(field) ? detail::AttributeFieldName(field) : StringView();
}

} // namespace rocks
