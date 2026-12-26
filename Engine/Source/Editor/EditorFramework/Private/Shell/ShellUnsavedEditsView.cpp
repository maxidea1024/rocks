#include "ShellUnsavedEditsView.h"

#include "../Rendering/ShellSceneConnection.h"
#include "ShellAssetRefresh.h"
#include "ShellAssetSource.h"

#include <AssetRuntime/AssetManager.h>
#include <EditorAssetSource/EditorAssetSource.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Documents/AutosaveParticipant.h>

namespace rocks::editor {

ShellUnsavedEditsView::ShellUnsavedEditsView(AssetEditing& editing, ShellAssetSource& source,
                                             const ShellSceneConnection& scene) noexcept
    : editing_(editing), source_(source), scene_(scene) {
}

bool ShellUnsavedEditsView::IsEditing() const noexcept {
    // 자동 저장이 이미 거래·끌기 도중인지를 답한다.
    return editing_.Autosave().AutosaveBlocked();
}

bool ShellUnsavedEditsView::IsUpdating() const noexcept {
    const AssetManager* manager = scene_.Manager();
    return source_.HasPendingWork() || (manager != nullptr && manager->PendingRefreshes() != 0) ||
           scene_.HasPendingWork();
}

bool ShellUnsavedEditsView::HasShownSaved(AssetId asset,
                                          const PackageFingerprint& fingerprint) const noexcept {
    return refresh_ != nullptr && refresh_->HasSent(asset, fingerprint);
}

Result<void> ShellUnsavedEditsView::PrepareCopy(AssetId asset) noexcept {
    return editing_.PrepareWrite(asset);
}

Result<void> ShellUnsavedEditsView::UseCopy(AssetId asset, StringView absolutePath) noexcept {
    EditorAssetSource* source = source_.Source();
    return source != nullptr ? source->SetEditedCopy(asset, absolutePath)
                             : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ShellUnsavedEditsView::UsePreviewCopy(AssetId preview, AssetId original,
                                                   StringView absolutePath,
                                                   const AssetCopyUse& use) noexcept {
    EditorAssetSource* source = source_.Source();
    return source != nullptr ? source->SetPreviewCopy(preview, original, absolutePath, use)
                             : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ShellUnsavedEditsView::UseSaved(AssetId asset) noexcept {
    EditorAssetSource* source = source_.Source();
    return source != nullptr ? source->ClearEditedCopy(asset)
                             : Result<void>::Failure(ErrorCode::NotReady);
}

bool ShellUnsavedEditsView::IsReading(StringView absolutePath) const noexcept {
    const EditorAssetSource* source = source_.Source();
    return source != nullptr && source->IsReadingEditedCopy(absolutePath);
}

Result<void> ShellUnsavedEditsView::Refresh(Span<const AssetId> assets) noexcept {
    AssetManager* manager = scene_.Manager();
    return manager != nullptr ? manager->RefreshAssets(assets)
                              : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace rocks::editor
