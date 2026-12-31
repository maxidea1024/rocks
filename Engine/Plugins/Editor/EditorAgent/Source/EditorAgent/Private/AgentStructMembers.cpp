#include "AgentStructMembers.h"

#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

AgentStructMembers::AgentStructMembers(StructView view) noexcept {
    if (view.IsEmpty()) {
        return;
    }

    const TypeSchema& schema = view.Schema();
    const usize count = schema.fields.Size();
    // 목록에는 테이블의 필드만 겹치지 않게 있으므로(등록 검사) 수가 같으면 모두 있다.
    if (schema.editor == nullptr || count > MaxMembers ||
        schema.editor->fieldOrder.Size() != count) {
        return;
    }

    for (usize index = 0; index < count; ++index) {
        const Span<const char> name =
            EffectiveToolName(schema.fields[view.FieldIndex(schema.editor->fieldOrder[index])]);
        names_[index] = StringView(name.Data(), name.Size());
    }

    count_ = count;
}

} // namespace rocks::editor
