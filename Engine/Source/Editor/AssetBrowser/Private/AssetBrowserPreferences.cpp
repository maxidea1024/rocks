#include "AssetBrowserPreferences.h"

#include <AssetBrowser/AssetBrowserUserSettings.generated.h>

namespace rocks::editor {

namespace {

// 설정 필드의 사용자 층 경로다(AssetBrowserUserSettings의 Settings 지정자·도구 이름과 같다).
constexpr StringView ViewModeTarget = "Editor.AssetBrowser.viewMode";
constexpr StringView ThumbnailSizeTarget = "Editor.AssetBrowser.thumbnailSize";

StringView NameOf(AssetBrowserViewMode mode) noexcept {
    return mode == AssetBrowserViewMode::List ? StringView("List") : StringView("Tiles");
}

StringView NameOf(AssetThumbnailSize size) noexcept {
    switch (size) {
    case AssetThumbnailSize::Tiny:
        return "Tiny";
    case AssetThumbnailSize::Small:
        return "Small";
    case AssetThumbnailSize::Medium:
        return "Medium";
    case AssetThumbnailSize::Large:
        return "Large";
    case AssetThumbnailSize::XLarge:
        return "XLarge";
    case AssetThumbnailSize::Huge:
        break;
    }

    return "Huge";
}

} // namespace

Result<void> AssetBrowserPreferences::SetViewMode(AssetBrowserViewMode mode) noexcept {
    if (Values().viewMode == mode) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.viewMode = mode;
        return Result<void>::Success();
    }

    return writer_.Write(ViewModeTarget, NameOf(mode));
}

Result<void> AssetBrowserPreferences::SetThumbnailSize(AssetThumbnailSize size) noexcept {
    if (Values().thumbnailSize == size) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.thumbnailSize = size;
        return Result<void>::Success();
    }

    return writer_.Write(ThumbnailSizeTarget, NameOf(size));
}

Result<void> AssetBrowserPreferences::Attach(config::ConfigContext& config,
                                             platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<AssetBrowserUserSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const AssetBrowserUserSettings*>(value.Value());
    return Result<void>::Success();
}

void AssetBrowserPreferences::Detach() noexcept {
    if (attached_ != nullptr) {
        own_ = *attached_;
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor
