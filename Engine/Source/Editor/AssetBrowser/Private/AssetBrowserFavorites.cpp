#include "AssetBrowserFavorites.h"

#include <AssetBrowser/AssetBrowserFavoriteSettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Settings/UserNameList.h>

namespace rocks::editor {

namespace {

constexpr StringView FavoriteFoldersTarget = "Editor.AssetBrowserFavorites.folders";

} // namespace

Span<const String> AssetBrowserFavorites::Folders() const noexcept {
    return attached_ != nullptr ? attached_->folders.View() : own_.View();
}

bool AssetBrowserFavorites::Contains(StringView folder) const noexcept {
    return ContainsUserName(Folders(), folder);
}

Result<void> AssetBrowserFavorites::Set(StringView folder, bool isFavorite) noexcept {
    if (Contains(folder) == isFavorite) {
        return Result<void>::Success();
    }

    Array<String> next(allocator_);
    StringBuilder<> text(allocator_);
    if (auto made = ToggleUserName(Folders(), folder, isFavorite, next, text); !made) {
        Log::Error(LogAssetBrowser, "The favorite folders could not be changed ({Error})",
                   ErrorCodeName(made.Error()));
        return made;
    }

    if (!writer_.IsAttached()) {
        own_ = Move(next);
        return Result<void>::Success();
    }

    return writer_.Write(FavoriteFoldersTarget, text.View());
}

Result<void> AssetBrowserFavorites::Attach(config::ConfigContext& config,
                                           platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<AssetBrowserFavoriteSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const AssetBrowserFavoriteSettings*>(value.Value());
    return Result<void>::Success();
}

void AssetBrowserFavorites::Detach() noexcept {
    if (attached_ != nullptr) {
        if (auto kept = CopyUserNames(attached_->folders.View(), own_); !kept) {
            Log::Warning(LogAssetBrowser,
                         "The favorite folders could not be kept after the settings were "
                         "released ({Error})",
                         ErrorCodeName(kept.Error()));
        }
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor
