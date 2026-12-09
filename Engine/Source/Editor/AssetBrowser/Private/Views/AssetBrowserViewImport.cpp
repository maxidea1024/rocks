#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../Actions/AssetBrowserFailure.h"
#include "../AssetBrowserLog.h"
#include "AssetBrowserDialogPrompter.h"
#include "AssetBrowserImportDialog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <UiCore/DragEvent.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Controls/Button.h>

// Asset Browser 본체의 임포트 부분이다(Docs/Design/RocksStrata 23.5절 세부 2–5): Import 단추·메뉴의
// 켜짐, 파일 열기 대화상자 요청(시스템 모달 task — STD59)과 결과, 재임포트, OS 파일 끌어 놓기.
namespace rocks::editor {

namespace {

// 동작을 시작하지 못한 이유를 경고한다(조용히 버리지 않는다).
void WarnImportStart(const Result<void>& started, StringView action) noexcept {
    if (!started) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not start to {Action} ({Error})",
                     action, ErrorCodeName(started.Error()));
    }
}

bool IsGamePath(StringView path) noexcept {
    return path == GameMount ||
           (path.StartsWith(GameMount) && path.ByteCount() > GameMount.ByteCount() &&
            path.Data()[GameMount.ByteCount()] == '/');
}

} // namespace

StringView AssetBrowserView::ImportFolderPath() const noexcept {
    const uint32 folder = CurrentFolder();
    if (folder == AssetBrowserNoFolder) {
        return StringView();
    }

    const StringView path = model_.Folder(folder)->path.View();
    return IsGamePath(path) ? path : StringView();
}

bool AssetBrowserView::CanImportInto(StringView folderPath) const noexcept {
    return session_.CanImport() && actions_ && !actions_->IsBusy() && importDialog_ &&
           !importDialog_->IsPending() && IsGamePath(folderPath);
}

bool AssetBrowserView::CanImportHere() const noexcept {
    return CanImportInto(ImportFolderPath());
}

ui::DragOverReply AssetBrowserView::DragFilesOver(uint32 folder,
                                                  const ui::OsFileDragOperation& files) noexcept {
    const AssetBrowserFolder* target = model_.Folder(folder);
    const AssetImporterTable* importers = session_.Importers();
    const Span<const String> paths = files.Paths();
    // 경로를 놓을 때만 주는 플랫폼이면 받을 파일 수를 모른다 — 놓을 때 정한다(임포터 없는 파일은
    // 실패 목록).
    const usize importable =
        importers != nullptr ? AssetBrowserActions::CountImportableFiles(*importers, paths) : 0;
    const bool accepted = target != nullptr && importers != nullptr &&
                          CanImportInto(target->path.View()) && (paths.IsEmpty() || importable > 0);
    ShowDropFooter(accepted ? importable : 0);
    return accepted ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
}

bool AssetBrowserView::DropFiles(uint32 folder, const ui::DragEvent& event) noexcept {
    const auto* files = ui::DragOperationCast<ui::OsFileDragOperation>(event.operation.Get());
    const bool accepted =
        files != nullptr && DragFilesOver(folder, *files) == ui::DragOverReply::Accept;
    ShowDropFooter(0);
    if (!accepted) {
        return false;
    }

    // 받을 수 있는 파일만이 아니라 놓은 파일 전부를 넘긴다(임포터 없는 파일은 실패 목록 — 사용자가
    // 왜 빠졌는지 안다). Import가 경로를 복사한다(연산의 경로는 이 콜백 안에서만 유효).
    const Span<const String> dropped = files->Paths();
    if (dropped.IsEmpty()) {
        Log::Warning(LogAssetBrowser, "The Asset Browser received a file drop without paths");
        return false;
    }

    Array<StringView> paths(allocator_);
    if (auto reserved = paths.TryReserve(dropped.Size()); !reserved) {
        WarnImportStart(reserved, "list the dropped files");
        return false;
    }

    for (const String& path : dropped) {
        (void)paths.TryPushBack(path.View());
    }

    actionUser_ = event.pointer.userId;
    WarnImportStart(actions_->Import(paths.View(), model_.Folder(folder)->path.View(),
                                     AssetBrowserActions::DoneCallback::CreateRaw(
                                         this, &AssetBrowserView::OnActionDone)),
                    "import the dropped files");
    return true;
}

bool AssetBrowserView::IsImportOwned(StringView path) const noexcept {
    // 엔진 콘텐츠는 읽기 전용이다. 판정은 색인 요약이다(디스크를 읽지 않는다 — STD54).
    if (!IsGamePath(path)) {
        return false;
    }

    auto parsed = ParseLogicalPath(allocator_, path);
    if (!parsed) {
        return false;
    }

    auto entry = session_.Service().Index().FindByPath(parsed.Value());
    if (!entry) {
        return false;
    }

    const AssetIndexEntry& found = *entry.Value();
    return found.importRecord.present && found.importRecord.owner == found.id;
}

void AssetBrowserView::OpenImportDialog() noexcept {
    if (!CanImportHere()) {
        return;
    }

    RequestFileDialog(AssetBrowserFileDialogPurpose::Import, ImportFolderPath());
}

void AssetBrowserView::ReimportSelection() noexcept {
    RebuildIfStale();
    Array<StringView> paths(allocator_);
    if (!MenuState().reimport || !SelectedAssetPaths(paths)) {
        return;
    }

    WarnImportStart(actions_->Reimport(paths.View(), AssetBrowserActions::DoneCallback::CreateRaw(
                                                         this, &AssetBrowserView::OnActionDone)),
                    "reimport");
}

void AssetBrowserView::ReimportSelectionWithNewFile() noexcept {
    RebuildIfStale();
    Array<StringView> paths(allocator_);
    if (!MenuState().reimportWithFile || !SelectedAssetPaths(paths) || paths.Size() != 1) {
        return;
    }

    RequestFileDialog(AssetBrowserFileDialogPurpose::ReimportWithFile, paths[0]);
}

void AssetBrowserView::ShowDialogFailure(AssetBrowserFileDialogPurpose purpose,
                                         ErrorCode error) noexcept {
    if (!prompter_) {
        return;
    }

    prompter_->ShowFailure({.action = purpose == AssetBrowserFileDialogPurpose::Import
                                          ? AssetBrowserActionKind::Import
                                          : AssetBrowserActionKind::Reimport,
                            .kind = AssetBrowserFailureKind::General,
                            .path = StringView(),
                            .error = error,
                            .diagnostic = AssetDiagnosticCode::None});
}

void AssetBrowserView::RequestFileDialog(AssetBrowserFileDialogPurpose purpose,
                                         StringView target) noexcept {
    // 대화상자는 창 호스트가 이번 프레임을 낸 뒤 연다(시스템 모달 task — STD59).
    const ui::UiHostServices* host = FindUiHostServices();
    ui::SystemModalService* service = host != nullptr ? host->SystemModal().Get() : nullptr;
    if (service == nullptr) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser has no system modal service; the file dialog cannot open");
        ShowDialogFailure(purpose, ErrorCode::Unsupported);
        return;
    }

    if (auto prepared = importDialog_->Prepare(purpose, target); !prepared) {
        WarnImportStart(prepared, "open the file dialog");
        return;
    }

    auto posted = service->Post(
        ui::SystemModalTask::CreateWeak(importDialog_, &AssetBrowserImportDialog::Run));
    if (!posted) {
        importDialog_->Cancel();
        WarnImportStart(posted, "open the file dialog");
        ShowDialogFailure(purpose, posted.Error());
    }
}

void AssetBrowserView::OnFilesPicked(AssetBrowserFileDialogPurpose purpose, StringView target,
                                     const Result<bool>& chosen,
                                     Span<const String> files) noexcept {
    if (!chosen) {
        Log::Warning(LogAssetBrowser, "The file dialog failed ({Error})",
                     ErrorCodeName(chosen.Error()));
        ShowDialogFailure(purpose, chosen.Error());
        return;
    }

    // 취소는 아무것도 하지 않는다.
    if (!chosen.Value() || files.IsEmpty()) {
        return;
    }

    Array<StringView> paths(allocator_);
    if (auto reserved = paths.TryReserve(files.Size()); !reserved) {
        WarnImportStart(reserved, "list the chosen files");
        return;
    }

    for (const String& file : files) {
        (void)paths.TryPushBack(file.View());
    }

    actionUser_ = 0;
    const auto done = [this]() noexcept {
        return AssetBrowserActions::DoneCallback::CreateRaw(this, &AssetBrowserView::OnActionDone);
    };
    if (purpose == AssetBrowserFileDialogPurpose::Import) {
        WarnImportStart(actions_->Import(paths.View(), target, done()), "import");
        return;
    }

    WarnImportStart(actions_->ReimportWithFile(target, paths[0], done()), "reimport");
}

} // namespace rocks::editor
