#include "ShellAssetReimport.h"

#include "ShellAssetEditing.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Import/ImportProgress.h>
#include <EditorFramework/Import/ImportReport.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <UiCore/Element.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ReimportTitleText = Loc("AssetWindow.Reimport.Title", "Reimport ''{Name}''");
// 기록 없는 에셋에 처음 넣을 때의 글이다.
constexpr TextLiteral ImportTitleText = Loc("AssetWindow.Import.Title", "Import ''{Name}''");
constexpr TextLiteral ImportFailedTitleText = Loc("AssetWindow.Import.FailedTitle", "Import");
constexpr TextLiteral ImportFailedText =
    Loc("AssetWindow.Import.Failed", "''{Name}'' could not be imported: {Reason}.");
constexpr TextLiteral ImportedFromText =
    Loc("AssetWindow.Import.SucceededFrom",
        "Successfully Imported: {Name} ({Type}) from file ({File})");
constexpr TextLiteral ReimportMissingTitleText =
    Loc("AssetWindow.Reimport.MissingTitle", "Reimport ''{Name}'': ''{File}'' was not found");
// 타입을 알 수 없는 에셋의 종류 이름이다.
constexpr TextLiteral ReimportUnknownTypeText = Loc("AssetWindow.Reimport.UnknownType", "Asset");
constexpr TextLiteral ReimportFailedTitleText = Loc("AssetWindow.Reimport.FailedTitle", "Reimport");
constexpr TextLiteral ReimportFailedText =
    Loc("AssetWindow.Reimport.Failed", "''{Name}'' could not be reimported: {Reason}.");
// 성공 알림 글이다(UE UEditorEngine::HandleImportNotification — Editor.cpp 639·648·656행).
constexpr TextLiteral ReimportedFromText =
    Loc("AssetWindow.Reimport.SucceededFrom",
        "Successfully Reimported: {Name} ({Type}) from file ({File})");
constexpr TextLiteral ReimportedMultipleText =
    Loc("AssetWindow.Reimport.SucceededMultiple",
        "Successfully Reimported: {Name} ({Type}) from file ({File}) and {Count} more");
constexpr TextLiteral ReimportedText =
    Loc("AssetWindow.Reimport.Succeeded", "Successfully Reimported: {Name} ({Type})");
// 성공 알림이 머무는 시간이다(UE ExpireDuration 3초).
constexpr float ReimportNoticeSeconds = 3.0f;

StringView SchemaText(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 경로에서 마지막 구분자 다음 자리다(구분자가 없으면 0).
usize LeafOffset(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/' && path.Data()[at - 1] != '\\') {
        --at;
    }

    return at;
}

StringView LeafOf(StringView path) noexcept {
    const usize at = LeafOffset(path);
    return path.SliceBytes(at, path.ByteCount() - at);
}

StringView DirectoryOf(StringView path) noexcept {
    const usize at = LeafOffset(path);
    return at == 0 ? StringView() : path.SliceBytes(0, at - 1);
}

} // namespace

ShellAssetReimport::ShellAssetReimport(Allocator& allocator, ShellAssetEditing& editing, AssetId id,
                                       TypeId type, ErrorPresenter&& showError) noexcept
    : allocator_(allocator), editing_(editing), id_(id), type_(type), showError_(Move(showError)) {
}

ShellAssetReimport::~ShellAssetReimport() noexcept {
    Release();
}

void ShellAssetReimport::SetElement(const SharedPtr<ui::Element>& element) noexcept {
    element_ = WeakPtr<ui::Element>(element);
}

void ShellAssetReimport::SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept {
    presenter_ = Move(presenter);
}

void ShellAssetReimport::Release() noexcept {
    released_ = true;
    // 대화상자가 떠 있으면 그 task가 대화상자를 쥔 채 끝내고, 결과는 끊긴 고리가 버린다.
    link_.Reset();
    dialog_.Reset();
    done_.Unbind();
}

bool ShellAssetReimport::IsBusy() const noexcept {
    return !released_ && (running_ || (dialog_ && dialog_->IsPending()));
}

bool ShellAssetReimport::OwnsRecord(const EditorPackageInfo& info) const noexcept {
    if (!checked_ || checkedGeneration_ != info.generation) {
        owned_ = false;
        if (!info.importRecord.IsEmpty()) {
            // 읽지 못하는 기록(더 새 스키마·손상)은 열 때 이미 알렸다 — 재임포트할 근거가 없다.
            auto record = ReadImportRecord(allocator_, id_, info.importRecord.View());
            if (!record && record.Error() == ErrorCode::OutOfMemory) {
                // 기록을 모르는 채 답을 굳히지 않는다 — 다음 물음에 다시 읽는다.
                return false;
            }

            owned_ = record && record.Value().owner == id_;
        }

        checked_ = true;
        checkedGeneration_ = info.generation;
    }

    return owned_;
}

bool ShellAssetReimport::CanFill(const EditorPackageInfo& info) const noexcept {
    const AssetImporterTable* importers = editing_.Assets().Importers();
    return info.importRecord.IsEmpty() && importers != nullptr &&
           importers->FindFiller(type_) != nullptr;
}

const EditorPackageInfo* ShellAssetReimport::WritablePackage() const noexcept {
    if (released_ || IsBusy() || !editing_.IsStarted() || !editing_.Assets().CanImport()) {
        return nullptr;
    }

    const EditorPackageInfo* info = editing_.Assets().Packages().Find(id_);
    const AssetDocument* document = editing_.Editing().FindDocument(id_);
    const bool isWritable = info != nullptr && document != nullptr && !info->readOnly &&
                            !info->writeProtected && !document->IsReadOnly();
    return isWritable ? info : nullptr;
}

bool ShellAssetReimport::CanReimport() const noexcept {
    const EditorPackageInfo* info = WritablePackage();
    return info != nullptr && (OwnsRecord(*info) || CanFill(*info));
}

const AssetImportSourceStatus*
ShellAssetReimport::MainSource(const AssetImportStatus& status) const noexcept {
    const AssetImporterTable* importers = editing_.Assets().Importers();
    const AssetImporter* importer =
        importers != nullptr ? importers->FindById(status.importerId) : nullptr;
    const Span<const StringView> roles =
        importer != nullptr ? importer->Info().roles : Span<const StringView>();
    const StringView role = roles.IsEmpty() ? DefaultImportSourceRole : roles[0];
    for (const AssetImportSourceStatus& source : status.sources) {
        if (source.role.View() == role) {
            return &source;
        }
    }

    // 고정 역할이 없는 임포터(원본 여럿이 같은 종류)는 첫 원본이다.
    return status.sources.IsEmpty() ? nullptr : &status.sources[0];
}

Result<void> ShellAssetReimport::EnsureDialog() noexcept {
    if (dialog_) {
        return Result<void>::Success();
    }

    EditorAssetSession& session = editing_.Assets();
    auto dialog = SharedPtr<ImportFileDialog>::TryMake(allocator_, allocator_, session.Importers(),
                                                       &session.Packages().Registry().Types());
    auto link = SharedPtr<Link>::TryMake(allocator_);
    if (!dialog || !link) {
        return Result<void>::Failure(!dialog ? dialog.Error() : link.Error());
    }

    link.Value()->owner = this;
    Link* target = link.Value().Get();
    dialog.Value()->SetOnPicked(ImportFileDialog::PickedCallback::CreateWeakLambda(
        link.Value(), [target](const Result<bool>& chosen, Span<const String> files) noexcept {
            target->owner->OnPicked(chosen, files);
        }));
    if (presenter_.IsBound()) {
        dialog.Value()->SetPresenter(Move(presenter_));
    }

    link_ = Move(link.Value());
    dialog_ = Move(dialog.Value());
    return Result<void>::Success();
}

Result<void> ShellAssetReimport::Request(AssetReimportMode mode, DoneCallback&& done) noexcept {
    if (released_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsBusy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!CanReimport()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = EnsureDialog(); !ready) {
        return ready;
    }

    done_ = Move(done);
    // 처음 넣는 에셋에는 다시 읽을 원본이 없다.
    const EditorPackageInfo* info = editing_.Assets().Packages().Find(id_);
    firstImport_ = info != nullptr && CanFill(*info);
    if (firstImport_) {
        if (!AskFile(StringView(),
                     Text::Format(ImportTitleText, {{"Name", Text::FromValue(AssetName())}}))) {
            Finish(false);
        }

        return Result<void>::Success();
    }

    AssetOperationReport report(allocator_);
    AssetImportStatus status(allocator_);
    if (auto shown = editing_.Assets().ReimportStatus(editing_.PathOf(id_), status, report);
        !shown) {
        Log::Warning(LogEditorFramework,
                     "The import record of '{Path}' could not be checked ({Error}, {Diagnostic})",
                     editing_.PathOf(id_), ErrorCodeName(shown.Error()),
                     StringView(AssetDiagnosticName(report.diagnostic.code)));
        ShowFailure(ImportFailureReasonText(shown.Error(), report.diagnostic.code));
        Finish(false);
        return Result<void>::Success();
    }

    // 임포터가 없으면 원본을 골라도 소용없으므로 파일을 묻기 전에 알린다(Docs/Design/BuildTargets
    // 3.15절 BD69).
    if (report.missingImporter.isMissing) {
        LogMissingImporter(editing_.PathOf(id_), report.missingImporter);
        ShowFailure(MissingImporterReasonText(report.missingImporter));
        Finish(false);
        return Result<void>::Success();
    }

    const AssetImportSourceStatus* source = MainSource(status);
    // 읽지 못하는 원본(InvalidSource)은 묻지 않는다 — 임포트가 까닭을 알린다.
    const bool missing = source != nullptr && source->state == AssetDiagnosticCode::MissingSource;
    // 고른 파일 하나로 원본을 바꿀 수 없는 임포터다. 새 파일을 청했으면 알리고, 기록된 원본이
    // 없으면 묻지 않고 재임포트가 없는 원본을 알리게 한다.
    const bool pickable = editing_.Assets().CanPickSource(status);
    if (mode == AssetReimportMode::NewFile && !pickable) {
        Log::Warning(LogEditorFramework,
                     "'{Path}' cannot be reimported from a chosen file: its importer {Importer} "
                     "takes no file extensions",
                     editing_.PathOf(id_), status.importerName.View());
        ShowFailure(ImportSourceNotPickableReasonText(status.importerName.View()));
        Finish(false);
        return Result<void>::Success();
    }

    if (mode == AssetReimportMode::NewFile || (missing && pickable)) {
        // 루트를 지금 배치에서 풀지 못했으면(path가 빔) 이름만 안다. 상대 경로를 폴더로 주면 현재
        // 폴더 기준의 엉뚱한 곳을 가리킬 수 있다.
        const StringView directory =
            source != nullptr ? DirectoryOf(source->path.View()) : StringView();
        const StringView fileName =
            source != nullptr ? LeafOf(source->relative.View()) : StringView();
        const Text name = Text::FromValue(AssetName());
        const Text title =
            mode == AssetReimportMode::Recorded
                ? Text::Format(ReimportMissingTitleText,
                               {{"Name", name.Clone()}, {"File", Text::FromValue(fileName)}})
                : Text::Format(ReimportTitleText, {{"Name", name.Clone()}});
        if (!AskFile(directory, title)) {
            Finish(false);
        }

        return Result<void>::Success();
    }

    Finish(Run({}));
    return Result<void>::Success();
}

Result<void> ShellAssetReimport::Import(const AssetWindowImport& import,
                                        DoneCallback&& done) noexcept {
    if (released_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsBusy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const EditorPackageInfo* info = WritablePackage();
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool unrecorded = info->importRecord.IsEmpty();
    const bool canStart = unrecorded ? !import.source.IsEmpty() &&
                                           (!import.change.importer.IsEmpty() || CanFill(*info))
                                     : OwnsRecord(*info);
    if (!canStart) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    done_ = Move(done);
    firstImport_ = unrecorded;
    Finish(Run(import));
    return Result<void>::Success();
}

Result<void> ShellAssetReimport::SourceFile(String& out, bool& exists) const noexcept {
    out.Clear();
    exists = false;
    if (released_ || !editing_.IsStarted()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const EditorPackageInfo* info = editing_.Assets().Packages().Find(id_);
    if (info == nullptr || !OwnsRecord(*info)) {
        return Result<void>::Success();
    }

    AssetOperationReport report(allocator_);
    AssetImportStatus status(allocator_);
    if (auto shown = editing_.Assets().ReimportStatus(editing_.PathOf(id_), status, report);
        !shown) {
        return shown;
    }

    const AssetImportSourceStatus* source = MainSource(status);
    if (source == nullptr) {
        return Result<void>::Success();
    }

    const bool located = !source->path.IsEmpty();
    exists = located && source->state != AssetDiagnosticCode::MissingSource;
    return out.TryAssign(located ? source->path.View() : source->relative.View());
}

bool ShellAssetReimport::AskFile(StringView directory, const Text& title) noexcept {
    const SharedPtr<ui::Element> element = element_.Lock();
    if (!element) {
        ShowFailure(ImportFailureReasonText(ErrorCode::NotReady, AssetDiagnosticCode::None));
        return false;
    }

    ImportFileDialogRequest request;
    request.title = title.Clone();
    request.directory = directory;
    request.outputType = type_;
    if (auto opened = ImportFileDialog::Open(dialog_, *element, Move(request)); !opened) {
        Log::Warning(LogEditorFramework,
                     "The file dialog to reimport '{Path}' could not open ({Error})",
                     editing_.PathOf(id_), ErrorCodeName(opened.Error()));
        ShowFailure(ImportFailureReasonText(opened.Error(), AssetDiagnosticCode::None));
        return false;
    }

    return true;
}

void ShellAssetReimport::OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept {
    if (!chosen) {
        Log::Warning(LogEditorFramework, "The file dialog to reimport '{Path}' failed ({Error})",
                     editing_.PathOf(id_), ErrorCodeName(chosen.Error()));
        ShowFailure(ImportFailureReasonText(chosen.Error(), AssetDiagnosticCode::None));
        Finish(false);
        return;
    }

    // 취소는 아무것도 하지 않는다.
    if (!chosen.Value() || files.IsEmpty()) {
        Finish(false);
        return;
    }

    // 파일을 고르는 동안 읽기 전용이 되는 등 조건이 바뀌었을 수 있다.
    if (!CanReimport()) {
        ShowFailure(ImportFailureReasonText(ErrorCode::InvalidArgument, AssetDiagnosticCode::None));
        Finish(false);
        return;
    }

    Finish(Run({.source = files[0].View()}));
}

bool ShellAssetReimport::Run(const AssetWindowImport& import) noexcept {
    running_ = true;
    ROCKS_ON_SCOPE_EXIT {
        running_ = false;
    };

    // 끌기나 열린 편집은 프로젝트 잠금과 같은 Busy라 먼저 갈라 알린다.
    AssetEditing& assets = editing_.Editing();
    if (!assets.CheckIdle() || !assets.History().CheckCommandEntry()) {
        Log::Warning(LogEditorFramework,
                     "'{Path}' was not reimported because another edit is in progress",
                     editing_.PathOf(id_));
        ShowFailure(ImportEditOpenReasonText());
        return false;
    }

    // 이름으로 고른 임포터는 기록이 없어도 진행을 알리는지 알 수 있다.
    const AssetImporterTable* importers = editing_.Assets().Importers();
    const AssetImporter* chosen = !import.change.importer.IsEmpty() && importers != nullptr
                                      ? importers->FindByName(import.change.importer)
                                      : nullptr;
    const bool reportsProgress =
        chosen != nullptr ? chosen->Info().reportsProgress
                          : editing_.Assets().ReimportReportsProgress(editing_.PathOf(id_));
    AssetOperationReport report(allocator_);
    Result<void> done = Result<void>::Success();
    {
        ImportProgress progress(ImportProgressKind::Reimport, 1, 0, progressWarned_,
                                reportsProgress);
        progress.EnterItem(AssetName());
        done = editing_.Assets().ReimportOpen(editing_.PathOf(id_), import.source, import.options,
                                              import.change, assets, report);
        if (!done && done.Error() == ErrorCode::Cancelled) {
            progress.MarkCancelled();
        }
    }

    const usize warnings = LogImportWarnings(editing_.PathOf(id_), report.warnings.View());
    // 진행 창에서 취소했다. 값은 되돌아갔으므로 알리지 않는다.
    if (!done && done.Error() == ErrorCode::Cancelled) {
        Log::Info(LogEditorFramework, "The reimport of '{Path}' was canceled",
                  editing_.PathOf(id_));
        return false;
    }

    if (!done) {
        Log::Error(LogEditorFramework, "'{Path}' could not be reimported ({Error}, {Diagnostic})",
                   editing_.PathOf(id_), ErrorCodeName(done.Error()),
                   StringView(AssetDiagnosticName(report.diagnostic.code)));
        const bool locked =
            done.Error() == ErrorCode::Busy && report.diagnostic.code == AssetDiagnosticCode::None;
        ShowFailure(locked ? ImportLockedReasonText()
                           : ImportFailureReasonText(done.Error(), report.diagnostic.code));
        return false;
    }

    Log::Info(LogEditorFramework, "'{Path}' was reimported", editing_.PathOf(id_));
    NotifySuccess(warnings);
    return true;
}

void ShellAssetReimport::Finish(bool reimported) noexcept {
    // 콜백이 다시 청해도 되게 꺼낸 뒤 부른다.
    const DoneCallback done = Move(done_);
    (void)done.ExecuteIfBound(reimported);
}

void ShellAssetReimport::NotifySuccess(usize warnings) noexcept {
    EditorNotifications* notifications = editing_.Notifications();
    if (notifications == nullptr) {
        return;
    }

    // 원본 이름은 이번에 적은 기록에서 읽는다(새 파일을 골랐으면 그 파일이다).
    EditorPackageSet& set = editing_.Assets().Packages();
    AssetOperationReport report(allocator_);
    AssetImportStatus status(allocator_);
    const bool recorded =
        static_cast<bool>(editing_.Assets().ReimportStatus(editing_.PathOf(id_), status, report));
    const AssetImportSourceStatus* source = recorded ? MainSource(status) : nullptr;

    Text type;
    const EditorPackageInfo* info = set.Find(id_);
    auto object = info != nullptr ? set.Registry().FindChild(set.Access(), info->package, "")
                                  : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    auto lease = object ? set.Registry().AcquireType(set.Access(), object.Value())
                        : Result<TypeLease>::Failure(object.Error());
    if (lease) {
        const auto& schema = lease.Value().Schema();
        type = Text::FromValue(schema.toolName.Size() != 0 ? SchemaText(schema.toolName)
                                                           : SchemaText(schema.name));
    } else {
        type = Text(ReimportUnknownTypeText);
    }

    const Text name = Text::FromValue(AssetName());
    ui::NotificationInfo notice(allocator_);
    if (source == nullptr) {
        notice.text =
            Text::Format(ReimportedText, {{"Name", name.Clone()}, {"Type", type.Clone()}});
    } else {
        const Text file = Text::FromValue(LeafOf(source->relative.View()));
        notice.text =
            status.sources.Size() == 1
                ? Text::Format(
                      Text(firstImport_ ? ImportedFromText : ReimportedFromText),
                      {{"Name", name.Clone()}, {"Type", type.Clone()}, {"File", file.Clone()}})
                : Text::Format(ReimportedMultipleText,
                               {{"Name", name.Clone()},
                                {"Type", type.Clone()},
                                {"File", file.Clone()},
                                {"Count", static_cast<uint64>(status.sources.Size() - 1)}});
    }

    notice.expireDuration = ReimportNoticeSeconds;
    notice.defaultState = ui::NotificationCompletionState::Success;
    if (warnings != 0) {
        notice.subText = ImportWarningsText(warnings);
        if (notifications->HasShowLog()) {
            (void)notifications->AddShowLogLink(notice);
        }
    }

    // 원인은 Add가 Warning으로 남긴다(RocksStrata STD93).
    (void)notifications->Add(Move(notice));
}

void ShellAssetReimport::ShowFailure(const Text& reason) noexcept {
    // 로그는 부르는 쪽이 남겼다. 창이 이미 사라졌으면 띄울 곳이 없다.
    const SharedPtr<ui::Element> element = element_.Lock();
    if (!element) {
        return;
    }

    (void)showError_.ExecuteIfBound(
        *element, Text(firstImport_ ? ImportFailedTitleText : ReimportFailedTitleText),
        Text::Format(Text(firstImport_ ? ImportFailedText : ReimportFailedText),
                     {{"Name", Text::FromValue(AssetName())}, {"Reason", reason.Clone()}}));
}

StringView ShellAssetReimport::AssetName() const noexcept {
    return LeafOf(editing_.PathOf(id_));
}

} // namespace rocks::editor
