#include <EditorViewport/AssetPreviewSettings.h>

#include <Config/ConfigContext.h>
#include <EditorViewport/AssetPreviewSettings.generated.h>

namespace rocks::editor {

const AssetPreviewProfile* SelectedPreviewProfile(const AssetPreviewSettings* settings) noexcept {
    if (settings == nullptr || settings->profiles.IsEmpty()) {
        return nullptr;
    }

    const int32 selected = settings->selectedProfile;
    const bool inRange = selected >= 0 && static_cast<usize>(selected) < settings->profiles.Size();
    return &settings->profiles[inRange ? static_cast<usize>(selected) : 0];
}

const AssetPreviewProfile* ConfiguredPreviewProfile(const config::ConfigContext* context) noexcept {
    if (context == nullptr) {
        return nullptr;
    }

    return SelectedPreviewProfile(static_cast<const AssetPreviewSettings*>(
        context->FindSettings(GeneratedType<AssetPreviewSettings>::Id())));
}

} // namespace rocks::editor
