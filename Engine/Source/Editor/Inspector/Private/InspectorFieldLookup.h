#pragma once

#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>

namespace rocks::editor {

// schema에서 도구 이름이 name인 필드 번호다(없으면 TypeLease::NoField — 객체 구획·Actor 배치가
// 도구 이름으로 필드를 찾는다, 29장 ST6d 세부 3).
inline usize FindFieldByToolName(const TypeSchema& schema, StringView name) noexcept {
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const Span<const char> tool = EffectiveToolName(schema.fields[index]);
        if (StringView(tool.Data(), tool.Size()) == name) {
            return index;
        }
    }

    return TypeLease::NoField;
}

} // namespace rocks::editor
