#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

ShellAssetBrowsing::ShellAssetBrowsing(Allocator& allocator) noexcept : panel_(allocator) {
}

Result<void> ShellAssetBrowsing::SetProvider(AssetBrowsingProvider& provider,
                                             StringView panel) noexcept {
    if (provider_ != nullptr && provider_ != &provider) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (panel.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto named = panel_.TryAssign(panel); !named) {
        return named;
    }

    provider_ = &provider;
    return Result<void>::Success();
}

void ShellAssetBrowsing::RemoveProvider(AssetBrowsingProvider& provider) noexcept {
    if (provider_ == &provider) {
        provider_ = nullptr;
    }
}

void ShellAssetBrowsing::SetPanelOpener(PanelOpener&& opener) noexcept {
    opener_ = Move(opener);
}

Result<void> ShellAssetBrowsing::SelectedAssets(Array<AssetId>& out) noexcept {
    if (provider_ == nullptr) {
        return Result<void>::Success();
    }

    return provider_->SelectedAssets(out);
}

Result<void> ShellAssetBrowsing::ShowAsset(AssetId asset) noexcept {
    if (opener_.IsBound() && !panel_.IsEmpty()) {
        // 닫힌 패널을 다시 열면 그 보기가 provider로 다시 걸린다.
        if (auto opened = opener_.Execute(panel_.View()); !opened) {
            Log::Warning(LogEditorFramework,
                         "The Asset Browser panel '{Panel}' could not be opened ({Error})",
                         panel_.View(), ErrorCodeName(opened.Error()));
        }
    }

    if (provider_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return provider_->ShowAsset(asset);
}

} // namespace rocks::editor
