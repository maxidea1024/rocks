#include "PreviewProfileLayout.h"

#include <Core/Delegate.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/AssetPreviewSettings.generated.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <Inspector/InspectorStructRows.h>
#include <Object/NativeClass.h>
#include <SettingsEditor/SettingsSectionEditing.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <SettingsEditor/SettingsSectionObject.h>

namespace rocks::editor {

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
    auto path = TryFormat(allocator_, "value.profiles[{}]", index);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    return AddStructFieldRows(layout, {.path = path.Value().View(),
                                       .schema = &GeneratedType<AssetPreviewProfile>::Schema()});
}

} // namespace rocks::editor
