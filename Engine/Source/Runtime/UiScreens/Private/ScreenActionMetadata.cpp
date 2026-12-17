#include <InputActions/InputActionSettings.h>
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

} // namespace rocks::ui
