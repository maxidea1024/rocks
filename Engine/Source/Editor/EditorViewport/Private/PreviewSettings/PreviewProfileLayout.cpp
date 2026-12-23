#include "PreviewProfileLayout.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/AssetPreviewSettings.generated.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <Object/EditorDisplayText.h>
#include <Object/NativeClass.h>
#include <SettingsEditor/SettingsSectionEditing.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <SettingsEditor/SettingsSectionObject.h>

namespace rocks::editor {

namespace {

const FieldSchema* FindProfileField(const TypeSchema& schema, Guid id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

} // namespace

void PreviewProfileLayout::NoteProfile(usize index) noexcept {
    if (noted_ == index) {
        return;
    }

    noted_ = index;
    refresh_.Request();
}

InspectorInstanceLayout PreviewProfileLayout::MakeLayout() noexcept {
    return {.type = TypeIdOf<SettingsSectionObject>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &PreviewProfileLayout::Customize)};
}

Result<void> PreviewProfileLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    if (auto hidden = layout.HideField("value"); !hidden) {
        return hidden;
    }

    const auto* settings = static_cast<const AssetPreviewSettings*>(editing_.Value());
    const AssetPreviewProfile* profile = SelectedPreviewProfile(settings);
    if (profile == nullptr) {
        return Result<void>::Success();
    }

    const usize index = static_cast<usize>(profile - settings->profiles.Data());
    // 필드 표는 ID 순이다. 선언 순서는 편집 블록에 있다.
    const TypeSchema& schema = GeneratedType<AssetPreviewProfile>::Schema();
    if (schema.editor == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StringView shownCategory{};
    for (const Guid id : schema.editor->fieldOrder) {
        const FieldSchema* field = FindProfileField(schema, id);
        if (field == nullptr || field->editor == nullptr ||
            field->editor->exposure == EditExposure::None) {
            continue;
        }

        const StringView category = FieldCategorySource(*field);
        if (category.IsEmpty()) {
            continue;
        }

        // 경로 행만 있는 범주는 표시 이름을 스스로 찾지 못한다(29장 ST6d4).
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
        auto path = TryFormat(allocator_, "value.profiles[{}].{}", index, toolName);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        InspectorCustomRow row;
        row.tag = toolName;
        row.field = path.Value().View();
        if (auto added = layout.AddCustomRow(category, Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
