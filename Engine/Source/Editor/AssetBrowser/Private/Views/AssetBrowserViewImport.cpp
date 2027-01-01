#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../Actions/AssetBrowserFailure.h"
#include "../AssetBrowserLog.h"
#include "../AssetBrowserWritablePath.h"
#include "AssetBrowserDialogPrompter.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/AtomicFileWrite.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <UiCore/DragEvent.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SearchBox.h>

// Asset Browser 본체의 임포트 부분이다(Docs/Design/RocksStrata 23.5절 세부 2–5): Import 단추·메뉴의
// 켜짐, 파일 열기 대화상자 요청(시스템 모달 task — STD59)과 결과, 재임포트, OS 파일 끌어 놓기,
// self-test 임포트 검사(세부 6).
namespace rocks::editor {

namespace {

constexpr TextLiteral ImportTitleText =
    Loc("AssetBrowser.ImportDialog.Title", "Import to ''{Folder}''");
constexpr TextLiteral ImportIntoTitleText =
    Loc("AssetBrowser.ImportIntoDialog.Title", "Import into ''{Name}''");
constexpr TextLiteral ReimportTitleText =
    Loc("AssetBrowser.ReimportDialog.Title", "Reimport ''{Name}''");

// 논리 경로의 마지막 구성 요소다.
StringView AssetNameOf(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/') {
        --at;
    }

    return path.SliceBytes(at, path.ByteCount() - at);
}

// 동작을 시작하지 못한 이유를 경고한다(조용히 버리지 않는다).
void WarnImportStart(const Result<void>& started, StringView action) noexcept {
    if (!started) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not start to {Action} ({Error})",
                     action, ErrorCodeName(started.Error()));
    }
}

// self-test 원본 자리·이름이다(프로젝트 루트 아래 — 23.5절 세부 6).
constexpr StringView SelfTestSourceFolder = "/Sources";
constexpr StringView SelfTestSourceFileName = "SelfTestRock.tga";
// 임포터가 없는 확장자의 원본 이름이다(쓰지 않는다 — 판정만 본다).
constexpr StringView SelfTestUnknownFileName = "SelfTestNotes.selftestunknown";
// 놓기로 만들어질 에셋이다(파일 이름 줄기 — STD52).
constexpr StringView SelfTestAssetPath = "/Game/SelfTestRock";
// self-test 원본 TGA다(비압축 32bit, 위에서 아래 — TGA 머리 18 byte 다음 BGRA 화소).
constexpr uint8 SelfTestTgaSide = 4;
constexpr usize TgaHeaderBytes = 18;
constexpr usize TgaPixelBytes = 4;
constexpr usize SelfTestTgaBytes =
    TgaHeaderBytes + usize{SelfTestTgaSide} * SelfTestTgaSide * TgaPixelBytes;
constexpr usize TgaImageTypeOffset = 2;
constexpr uint8 TgaUncompressedTrueColor = 2;
constexpr usize TgaWidthOffset = 12;
constexpr usize TgaHeightOffset = 14;
constexpr usize TgaBitsOffset = 16;
constexpr uint8 TgaBitsPerPixel = 32;
constexpr usize TgaDescriptorOffset = 17;
// 위에서 아래(bit 5)와 알파 8 bit다.
constexpr uint8 TgaTopLeftAlpha8 = 0x28;
// 화소 색이다(B·G·R·A).
constexpr uint8 SelfTestTgaPixel[TgaPixelBytes] = {0x40, 0x80, 0xC0, 0xFF};

void FillSelfTestTga(uint8 (&bytes)[SelfTestTgaBytes]) noexcept {
    for (uint8& byte : bytes) {
        byte = 0;
    }

    bytes[TgaImageTypeOffset] = TgaUncompressedTrueColor;
    bytes[TgaWidthOffset] = SelfTestTgaSide;
    bytes[TgaHeightOffset] = SelfTestTgaSide;
    bytes[TgaBitsOffset] = TgaBitsPerPixel;
    bytes[TgaDescriptorOffset] = TgaTopLeftAlpha8;
    for (usize at = TgaHeaderBytes; at < SelfTestTgaBytes; ++at) {
        bytes[at] = SelfTestTgaPixel[(at - TgaHeaderBytes) % TgaPixelBytes];
    }
}

} // namespace

StringView AssetBrowserView::ImportFolderPath() const noexcept {
    const uint32 folder = CurrentFolder();
    if (folder == AssetBrowserNoFolder) {
        return StringView();
    }

    const AssetBrowserFolder& found = *model_.Folder(folder);
    return found.IsWritable() ? found.path.View() : StringView();
}

bool AssetBrowserView::CanImportInto(StringView folderPath) const noexcept {
    return session_.CanImport() && actions_ && !actions_->IsBusy() && importDialog_ &&
           !importDialog_->IsPending() && IsAssetBrowserWritablePath(session_.Layout(), folderPath);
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
    if (!IsAssetBrowserWritablePath(session_.Layout(), path)) {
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
    return found.importRecord.CanReimport(found.id);
}

TypeId AssetBrowserView::AssetTypeAt(StringView path) const noexcept {
    auto parsed = ParseLogicalPath(allocator_, path);
    if (!parsed) {
        return TypeId{};
    }

    auto entry = session_.Service().Index().FindByPath(parsed.Value());
    return entry ? entry.Value()->type : TypeId{};
}

void AssetBrowserView::OpenImportDialog() noexcept {
    if (!CanImportHere()) {
        return;
    }

    RequestFileDialog(AssetBrowserFileDialogPurpose::Import, ImportFolderPath());
}

void AssetBrowserView::ShowUnfiltered(uint32 folder) noexcept {
    query_.Clear();
    if (auto cleared = search_->SetText(StringView()); !cleared) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not clear the search ({Error})",
                     ErrorCodeName(cleared.Error()));
    }

    Navigate(folder, true);
    if (!typeFilter_.IsEmpty()) {
        typeFilter_.Clear();
        RefreshAssets(false);
    }
}

Result<void> AssetBrowserView::ImportInto(StringView folderPath) noexcept {
    RebuildIfStale();
    const uint32 folder = model_.FindFolderByPath(folderPath);
    const AssetBrowserFolder* found = model_.Folder(folder);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (found->pending || !found->IsWritable()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 임포트할 수 없는 세션(임포터 없음·엔진 전용·닫힘)과 이미 도는 임포트를 나눈다.
    if (!session_.CanImport() || !actions_ || !importDialog_) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser cannot import into '{Path}' (the session has no importer)",
                     found->path.View());
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (actions_->IsBusy() || importDialog_->IsPending()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 모델 폴더 포인터는 이동 너머로 쥐지 않는다 — 경로를 복사한다.
    String path(allocator_);
    if (auto copied = path.TryAssign(found->path.View()); !copied) {
        return copied;
    }

    // 임포트 결과가 보이게 그 폴더로 간 뒤 그 폴더 대상으로 연다.
    ShowUnfiltered(folder);
    RequestFileDialog(AssetBrowserFileDialogPurpose::Import, path.View());
    return Result<void>::Success();
}

void AssetBrowserView::ImportIntoSelection() noexcept {
    RebuildIfStale();
    Array<StringView> paths(allocator_);
    if (!MenuState().importInto || !SelectedAssetPaths(paths) || paths.Size() != 1) {
        return;
    }

    RequestFileDialog(AssetBrowserFileDialogPurpose::ImportInto, paths[0]);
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

    auto checked = actions_->CheckNewSource(paths[0]);
    if (!checked) {
        WarnImportStart(Result<void>::Failure(checked.Error()), "reimport");
        return;
    }

    if (checked.Value()) {
        RequestFileDialog(AssetBrowserFileDialogPurpose::ReimportWithFile, paths[0]);
    }
}

void AssetBrowserView::ShowDialogFailure(AssetBrowserFileDialogPurpose purpose,
                                         ErrorCode error) noexcept {
    if (!prompter_) {
        return;
    }

    prompter_->ShowFailure({.action = purpose == AssetBrowserFileDialogPurpose::Import
                                          ? AssetBrowserActionKind::Import
                                      : purpose == AssetBrowserFileDialogPurpose::ImportInto
                                          ? AssetBrowserActionKind::ImportInto
                                          : AssetBrowserActionKind::Reimport,
                            .kind = AssetBrowserFailureKind::General,
                            .path = StringView(),
                            .error = error,
                            .diagnostic = AssetDiagnosticCode::None});
}

void AssetBrowserView::RequestFileDialog(AssetBrowserFileDialogPurpose purpose,
                                         StringView target) noexcept {
    if (importDialog_->IsPending()) {
        WarnImportStart(Result<void>::Failure(ErrorCode::Busy), "open the file dialog");
        return;
    }

    Result<void> opened = dialogTarget_.TryAssign(target);
    if (opened) {
        const bool import = purpose == AssetBrowserFileDialogPurpose::Import;
        const bool into = purpose == AssetBrowserFileDialogPurpose::ImportInto;
        dialogPurpose_ = purpose;
        ImportFileDialogRequest request;
        request.title = import
                            ? Text::Format(ImportTitleText, {{"Folder", Text::FromValue(target)}})
                            : Text::Format(into ? ImportIntoTitleText : ReimportTitleText,
                                           {{"Name", Text::FromValue(AssetNameOf(target))}});
        request.multiple = import;
        // 넣을 수 있는 파일은 그 타입의 임포터가 읽는 것뿐이다.
        request.outputType = into ? AssetTypeAt(target) : TypeId{};
        opened = ImportFileDialog::Open(importDialog_, *this, Move(request));
    }

    if (!opened) {
        WarnImportStart(opened, "open the file dialog");
        ShowDialogFailure(purpose, opened.Error());
    }
}

void AssetBrowserView::OnFilesPicked(const Result<bool>& chosen,
                                     Span<const String> files) noexcept {
    const AssetBrowserFileDialogPurpose purpose = dialogPurpose_;
    const StringView target = dialogTarget_.View();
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

    if (purpose == AssetBrowserFileDialogPurpose::ImportInto) {
        WarnImportStart(actions_->ImportInto(target, paths[0], done()), "import");
        return;
    }

    WarnImportStart(actions_->ReimportWithFile(target, paths[0], done()), "reimport");
}

bool AssetBrowserView::CheckImport() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };

    // 켜짐: /Game에서만이다(Import 단추·빈 자리 메뉴는 CanImportHere를 묶는다).
    const uint32 game = model_.FindFolderByPath(GameMount);
    const uint32 engine = model_.FindFolderByPath(EngineMount);
    expect(game != AssetBrowserNoFolder && engine != AssetBrowserNoFolder,
           "the /Game and /Engine folders are listed");
    if (game == AssetBrowserNoFolder || engine == AssetBrowserNoFolder || !actions_) {
        return false;
    }

    expect(import_ && import_->HasEnabledBinding(), "the Import button binds its enabled state");
    Navigate(engine, true);
    expect(!CanImportHere(), "Import is disabled in /Engine");
    Navigate(AssetBrowserNoFolder, true);
    expect(!CanImportHere(), "Import is disabled in All");
    Navigate(game, true);
    expect(CanImportHere(), "Import is enabled in /Game");

    // 원본: 프로젝트 Sources에 작은 TGA를 쓴다.
    String folder(allocator_);
    String source(allocator_);
    String unknown(allocator_);
    const bool named = folder.TryAssign(session_.Layout().Root()) &&
                       folder.TryAppend(SelfTestSourceFolder) && source.TryAssign(folder.View()) &&
                       source.TryAppend("/") && source.TryAppend(SelfTestSourceFileName) &&
                       unknown.TryAssign(folder.View()) && unknown.TryAppend("/") &&
                       unknown.TryAppend(SelfTestUnknownFileName);
    uint8 tga[SelfTestTgaBytes];
    FillSelfTestTga(tga);
    const bool written = named && WriteFileAtomically(platform::PhysicalFileSystem(), allocator_,
                                                      folder.View(), SelfTestSourceFileName,
                                                      Span<const uint8>(tga, SelfTestTgaBytes))
                                      .IsOk();
    expect(written, "the self-test source file is written");
    auto operation = SharedPtr<ui::OsFileDragOperation>::TryMake(allocator_, allocator_);
    expect(operation.IsOk(), "an OS file drag operation can be made");
    if (!written || !operation) {
        return false;
    }

    // OS 끌기 판정·놓기(지금 폴더 /Game — 라우팅·bubble은 UiFramework 시험 몫).
    ui::OsFileDragOperation& files = *operation.Value();
    const ui::DragEvent event{.pointer = {}, .modifiers = {}, .operation = operation.Value()};
    expect(files.SetPaths(Span<const String>(&unknown, 1)).IsOk() &&
               DragOverArea(event) == ui::DragOverReply::Reject && footerDrop_ == 0 &&
               !DropOnArea(event),
           "a file without an importer is rejected");
    expect(files.SetPaths(Span<const String>(&source, 1)).IsOk() &&
               DragOverFolder(AssetBrowserAllViewKey, event) == ui::DragOverReply::Reject,
           "All rejects the file drop");
    expect(DragOverArea(event) == ui::DragOverReply::Accept && footerDrop_ == 1,
           "/Game accepts the TGA file and the footer counts it");
    LeaveArea(event);
    expect(footerDrop_ == 0, "leaving the drop target restores the footer");
    expect(DragOverArea(event) == ui::DragOverReply::Accept && DropOnArea(event) &&
               footerDrop_ == 0,
           "dropping the TGA file starts the import");
    expect(!actions_->IsBusy() && IsImportOwned(SelfTestAssetPath),
           "the dropped file is imported into /Game without a question");

    // 되돌리기·다시 하기·재임포트다(끝남 콜백으로 끝을 본다 — 물음이 없으면 동기).
    uint32 finished = 0;
    const auto done = [&finished]() noexcept {
        return AssetBrowserActions::DoneCallback::CreateLambda(
            [&finished](const AssetBrowserActionResult&) noexcept { ++finished; });
    };
    expect(actions_->Undo(done()).IsOk() && finished == 1 && !actions_->IsBusy() &&
               !IsImportOwned(SelfTestAssetPath),
           "Undo removes the imported asset");
    expect(actions_->Redo(done()).IsOk() && finished == 2 && !actions_->IsBusy() &&
               IsImportOwned(SelfTestAssetPath),
           "Redo brings the imported asset back");
    const StringView reimported[] = {SelfTestAssetPath};
    expect(actions_->Reimport(reimported, done()).IsOk() && finished == 3 && !actions_->IsBusy() &&
               IsImportOwned(SelfTestAssetPath),
           "Reimport runs from the recorded source");
    RebuildIfStale();
    return passed;
}

} // namespace rocks::editor
