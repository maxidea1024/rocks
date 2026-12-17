#include <InputActions/InputActionSettings.h>
#include <UiScreens/ScreenActionInfo.h>
#include <UiScreens/ScreenActionMetadata.generated.h>
#include <UiScreens/ScreenActionMetadata.h>

namespace rocks::ui {

ScreenActionMetadata ScreenActionMetadataOf(const input::InputActionSettings& settings) noexcept {
    if (!settings.mappingSettings.HasValue()) {
        return ScreenActionMetadata{};
    }

    const ScreenActionMetadata* metadata =
        settings.mappingSettings.Value().metadata.Get<ScreenActionMetadata>();
    return metadata != nullptr ? *metadata : ScreenActionMetadata{};
}

void ReadScreenActionInfo(const input::InputActionSettings& settings,
                          ScreenActionInfo& out) noexcept {
    const ScreenActionMetadata metadata = ScreenActionMetadataOf(settings);
    out.description = settings.description.Clone();
    out.navBarPriority = metadata.navBarPriority;
    out.isGeneric = metadata.isGenericInputAction;
}

} // namespace rocks::ui
