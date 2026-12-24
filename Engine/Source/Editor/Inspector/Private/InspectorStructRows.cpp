#include <Inspector/InspectorStructRows.h>

#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Object/EditorDisplayText.h>

namespace rocks::editor {

namespace {

const FieldSchema* FindStructRowField(const TypeSchema& schema, Guid id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

bool HasStructRow(const FieldSchema& field) noexcept {
    return field.kind != FieldKind::Event && field.editor != nullptr &&
           field.editor->exposure != EditExposure::None &&
           !HasFlag(field.editor->flags, FieldEditFlags::InlineToggle) &&
           !FieldCategorySource(field).IsEmpty();
}

} // namespace

Result<void> AddStructFieldRows(InspectorLayoutBuilder& layout,
                                const InspectorStructRows& rows) noexcept {
    // 필드 표는 ID 순이다. 선언 순서는 편집 블록에 있다.
    if (rows.schema == nullptr || rows.schema->editor == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StringView shownCategory{};
    for (const Guid id : rows.schema->editor->fieldOrder) {
        const FieldSchema* field = FindStructRowField(*rows.schema, id);
        if (field == nullptr || !HasStructRow(*field) ||
            (rows.filter.IsBound() && !rows.filter.Execute(*field))) {
            continue;
        }

        // 경로 행만 있는 범주는 표시 이름을 스스로 찾지 못한다(29장 ST6d4).
        const StringView category = FieldCategorySource(*field);
        if (category != shownCategory) {
            auto name = CategoryText(category);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (auto edited = layout.EditCategory(category, InspectorCategoryPriority::Default,
                                                  Move(name.Value()));
                !edited) {
                return edited;
            }

            shownCategory = category;
        }

        const Span<const char> tool = EffectiveToolName(*field);
        const StringView toolName(tool.Data(), tool.Size());
        auto path = TryFormat(layout.GetAllocator(), "{}{}{}", rows.path,
                              rows.path.IsEmpty() ? "" : ".", toolName);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        InspectorCustomRow row;
        row.tag = toolName;
        row.field = path.Value().View();
        row.advanced = HasFlag(field->editor->flags, FieldEditFlags::Advanced);
        if (auto added = layout.AddCustomRow(category, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
