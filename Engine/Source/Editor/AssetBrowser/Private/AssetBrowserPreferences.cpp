#include "AssetBrowserPreferences.h"

#include <AssetBrowser/AssetBrowserUserSettings.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

// 설정 필드의 사용자 층 경로다(AssetBrowserUserSettings의 Settings 지정자·도구 이름과 같다).
constexpr StringView ViewModeTarget = "Editor.AssetBrowser.viewMode";
constexpr StringView ThumbnailSizeTarget = "Editor.AssetBrowser.thumbnailSize";
constexpr StringView ShowSourcesTarget = "Editor.AssetBrowser.showSources";
constexpr StringView SourcesWidthTarget = "Editor.AssetBrowser.sourcesWidth";
constexpr StringView ExpandProjectTarget = "Editor.AssetBrowser.expandProject";
constexpr StringView ShowFavoritesTarget = "Editor.AssetBrowser.showFavorites";
constexpr StringView ExpandFavoritesTarget = "Editor.AssetBrowser.expandFavorites";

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

Result<void> AssetBrowserPreferences::SetFlag(bool AssetBrowserUserSettings::* field,
                                              StringView target, bool value) noexcept {
    if (Values().*field == value) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.*field = value;
        return Result<void>::Success();
    }

    return writer_.Write(target, value ? StringView("true") : StringView("false"));
}

Result<void> AssetBrowserPreferences::SetShowSources(bool show) noexcept {
    return SetFlag(&AssetBrowserUserSettings::showSources, ShowSourcesTarget, show);
}

Result<void> AssetBrowserPreferences::SetExpandProject(bool expand) noexcept {
    return SetFlag(&AssetBrowserUserSettings::expandProject, ExpandProjectTarget, expand);
}

Result<void> AssetBrowserPreferences::SetShowFavorites(bool show) noexcept {
    return SetFlag(&AssetBrowserUserSettings::showFavorites, ShowFavoritesTarget, show);
}

Result<void> AssetBrowserPreferences::SetExpandFavorites(bool expand) noexcept {
    return SetFlag(&AssetBrowserUserSettings::expandFavorites, ExpandFavoritesTarget, expand);
}

Result<void> AssetBrowserPreferences::SetSourcesWidth(float width) noexcept {
    if (!math::IsFinite(width) || width <= 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Values().sourcesWidth == width) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.sourcesWidth = width;
        return Result<void>::Success();
    }

    char storage[32] = {};
    FixedStringBuilder text{Span<char>(storage)};
    if (auto written = text.TryAppendFormat("{}", width); !written) {
        return written;
    }

    return writer_.Write(SourcesWidthTarget, text.View());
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
