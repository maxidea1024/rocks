#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// schema에서 멤버 이름이 name인 필드의 id다. 없으면 빈 id다.
inline Guid FieldIdOf(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

} // namespace rocks::editor
