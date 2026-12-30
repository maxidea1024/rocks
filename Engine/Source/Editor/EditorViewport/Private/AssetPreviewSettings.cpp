#include <EditorViewport/AssetPreviewSettings.h>

#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <EditorViewport/AssetPreviewSettings.generated.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral UnnamedPreviewProfileText =
    Loc("EditorViewport.PreviewSettings.Unnamed", "Profile {Number}");

} // namespace

AssetPreviewSettings::AssetPreviewSettings(Allocator& allocator) noexcept : profiles(allocator) {
    AssetPreviewProfile standard(allocator);
    if (standard.name.TryAssign(DefaultPreviewProfileName)) {
        (void)profiles.TryPushBack(Move(standard));
    }
}

const AssetPreviewProfile* SelectedPreviewProfile(const AssetPreviewSettings* settings) noexcept {
    if (settings == nullptr || settings->profiles.IsEmpty()) {
        return nullptr;
    }

    return &settings->profiles[SelectedPreviewProfileIndex(*settings)];
}

usize SelectedPreviewProfileIndex(const AssetPreviewSettings& settings) noexcept {
    const int32 selected = settings.selectedProfile;
    const bool inRange = selected >= 0 && static_cast<usize>(selected) < settings.profiles.Size();
    return inRange ? static_cast<usize>(selected) : 0;
}

Text PreviewProfileLabel(StringView name, usize index) noexcept {
    return name.IsEmpty() ? Text::Format(Text(UnnamedPreviewProfileText),
                                         {{"Number", static_cast<uint64>(index + 1)}})
                          : Text::FromValue(name);
}

const AssetPreviewSettings* FindPreviewSettings(const config::ConfigContext* context) noexcept {
    return context != nullptr ? static_cast<const AssetPreviewSettings*>(context->FindSettings(
                                    GeneratedType<AssetPreviewSettings>::Id()))
                              : nullptr;
}

const AssetPreviewProfile* ConfiguredPreviewProfile(const config::ConfigContext* context) noexcept {
    return SelectedPreviewProfile(FindPreviewSettings(context));
}

} // namespace rocks::editor
