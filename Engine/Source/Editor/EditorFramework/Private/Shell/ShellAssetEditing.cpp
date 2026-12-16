#include "ShellAssetEditing.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>

namespace rocks::editor {

ShellAssetEditing::ShellAssetEditing(Allocator& allocator, EditorAssetSession& assets,
                                     EditorLevelSession& levels,
                                     const AssetPreSaveHooks* preSave) noexcept
    : assets_(assets), levels_(levels),
      editing_(allocator, assets.Packages(), levels.Documents(), {}, preSave) {
}

ShellAssetEditing::~ShellAssetEditing() noexcept {
    (void)SetAutosave(nullptr);
}

Result<void> ShellAssetEditing::Start() noexcept {
    return editing_.Start();
}

Result<AssetDocument*> ShellAssetEditing::Open(AssetId id, AssetDiagnostic* failure) noexcept {
    if (!editing_.IsStarted()) {
        return Result<AssetDocument*>::Failure(ErrorCode::NotReady);
    }

    if (AssetDocument* existing = editing_.FindDocument(id)) {
        return Result<AssetDocument*>::Success(existing);
    }

    EditorPackageSet& set = assets_.Packages();
    const bool wasOpen = set.Find(id) != nullptr;
    if (!wasOpen) {
        if (auto opened = set.Open(id, nullptr, failure); !opened) {
            return Result<AssetDocument*>::Failure(opened.Error());
        }
    }

    auto document = editing_.OpenDocument(id);
    if (!document && !wasOpen) {
        // 이 호출이 연 패키지만 닫는다(깨끗하다 — 닫기 실패는 열린 채 남을 뿐이다).
        if (auto closed = set.Close(id); !closed) {
            Log::Warning(LogEditorFramework,
                         "The package {Id} opened for an asset window could not be closed after "
                         "the document failed ({Error})",
                         id, ErrorCodeName(closed.Error()));
        }
    }

    return document;
}

Result<void> ShellAssetEditing::Save(AssetId id, AssetDiagnostic* failure) noexcept {
    if (!editing_.IsStarted()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto scope = assets_.BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    auto saved = editing_.Save(id, scope.Value().Lock(), {}, nullptr, failure);
    if (saved && autosave_ != nullptr && autosave_->IsStarted()) {
        if (auto forgot = autosave_->ForgetPackage(id); !forgot) {
            Log::Warning(LogEditorFramework,
                         "The autosave entry of a saved asset could not be removed ({Error}); the "
                         "next autosave tick removes it",
                         ErrorCodeName(forgot.Error()));
        }
    }

    return saved;
}

Result<void> ShellAssetEditing::CloseDocument(AssetDocument& document) noexcept {
    return editing_.CloseDocument(document);
}

Result<void> ShellAssetEditing::DirtyPackages(Array<AssetId>& out) const noexcept {
    const EditorPackageSet& set = assets_.Packages();
    const AssetId level = levels_.LevelId();
    for (usize at = 0; at < set.Count(); ++at) {
        const EditorPackageInfo& info = set.At(at);
        if (info.dirty && info.id != level) {
            if (auto pushed = out.TryPushBack(info.id); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ShellAssetEditing::SetAutosave(AutosaveService* autosave) noexcept {
    if (autosave == autosave_) {
        return Result<void>::Success();
    }

    if (autosave_ != nullptr) {
        autosave_->RemoveParticipant(editing_.Autosave());
        autosave_ = nullptr;
    }

    if (autosave != nullptr) {
        if (auto added = autosave->AddParticipant(editing_.Autosave()); !added) {
            return added;
        }

        autosave_ = autosave;
    }

    return Result<void>::Success();
}

EditCommands& ShellAssetEditing::Commands() noexcept {
    return levels_.Commands();
}

} // namespace rocks::editor
