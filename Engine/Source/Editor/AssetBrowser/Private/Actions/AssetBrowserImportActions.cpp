#include "AssetBrowserActions.h"
#include "AssetBrowserImportProgress.h"

#include "../AssetBrowserLog.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/DuplicateNameSequence.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

// Asset Browser 임포트·재임포트 흐름이다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23.4절 세부
// 2–7).
namespace rocks::editor {

namespace {

// 정리한 이름을 담을 builder의 inline 크기다(이름 상한 64 byte에 접두·정리 여유).
constexpr usize ImportNameInlineBytes = 128;
// UTF-8 이어지는 byte(10xxxxxx)를 가리는 표지다.
constexpr uint8 Utf8ContinuationMask = 0xC0u;
constexpr uint8 Utf8ContinuationBits = 0x80u;

// OS 경로의 마지막 구성 요소다('/'·'\' 뒤).
StringView FileNameOf(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/' && path.Data()[at - 1] != '\\') {
        --at;
    }

    return path.SliceBytes(at, path.ByteCount() - at);
}

// 마지막 '.' 확장자를 뗀 줄기다(점이 없으면 그대로, ".png"는 빈 줄기).
StringView StemOf(StringView name) noexcept {
    usize at = name.ByteCount();
    while (at > 0 && name.Data()[at - 1] != '.') {
        --at;
    }

    return at == 0 ? name : name.SliceBytes(0, at - 1);
}

// text를 limit byte 안에서 code point 경계로 자른 길이다.
usize CodePointPrefix(StringView text, usize limit) noexcept {
    if (text.ByteCount() <= limit) {
        return text.ByteCount();
    }

    usize at = limit;
    while (at > 0 &&
           (static_cast<uint8>(text.Data()[at]) & Utf8ContinuationMask) == Utf8ContinuationBits) {
        --at;
    }

    return at;
}

StringView ReasonName(AssetBrowserImportFailureReason reason) noexcept {
    switch (reason) {
    case AssetBrowserImportFailureReason::NoImporter:
        return "no importer";
    case AssetBrowserImportFailureReason::InvalidName:
        return "invalid name";
    case AssetBrowserImportFailureReason::UnsavedEdits:
        return "unsaved edits";
    case AssetBrowserImportFailureReason::Locked:
        return "project locked";
    case AssetBrowserImportFailureReason::Failed:
        return "failed";
    case AssetBrowserImportFailureReason::LeftInTrash:
        return "left in trash";
    }

    return "failed";
}

} // namespace

Result<void> AssetBrowserActions::Import(Span<const StringView> files, StringView targetFolder,
                                         DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Import, rocks::Move(onDone)); !begun) {
        return begun;
    }

    // 쓸 수 있는 콘텐츠 아래만 받는다(23장 STD52 — 엔진 콘텐츠는 명령 도구로).
    // 대상은 마운트 뿌리("/Game")이거나 그 아래 논리 폴더다(뿌리는 논리 경로가 아니다).
    const ProjectLayout& layout = session_.Layout();
    auto root = layout.ParseMount(targetFolder);
    if (!root) {
        Fail(root.Error(), targetFolder);
        return Result<void>::Success();
    }

    const bool isRoot = root.Value() != AssetMount::None;
    auto folder = isRoot ? Result<LogicalPath>::Failure(ErrorCode::InvalidArgument)
                         : layout.ParsePath(targetFolder);
    const AssetMount mount = folder ? layout.MountOf(folder.Value()) : root.Value();
    if (!session_.CanImport() || !IsEditableContentMount(layout, mount)) {
        Fail(ErrorCode::InvalidArgument, targetFolder);
        return Result<void>::Success();
    }

    const StringView folderText = isRoot ? layout.MountName(mount) : folder.Value().Text();

    if (auto reserved = imports_.TryReserve(files.Size()); !reserved) {
        Fail(reserved.Error(), targetFolder);
        return Result<void>::Success();
    }

    for (const StringView file : files) {
        if (auto planned = PlanImport(file, folderText); !planned) {
            Fail(planned.Error(), file);
            return Result<void>::Success();
        }
    }

    auto group = session_.BeginGroup();
    if (!group) {
        Fail(group.Error(), targetFolder);
        return Result<void>::Success();
    }

    group_ = rocks::Move(group.Value());
    RunImports();
    return Result<void>::Success();
}

usize AssetBrowserActions::CountImportableFiles(const AssetImporterTable& importers,
                                                Span<const String> paths) noexcept {
    usize count = 0;
    for (const String& path : paths) {
        auto extension = Path::Extension(path.View());
        if (extension && !extension.Value().IsEmpty() &&
            importers.FindByExtension(extension.Value()) != nullptr) {
            ++count;
        }
    }

    return count;
}

Result<void> AssetBrowserActions::PlanImport(StringView file, StringView folder) noexcept {
    const AssetImporter* importer = session_.FindImporter(file);
    if (importer == nullptr) {
        AddImportFailure(file, AssetBrowserImportFailureReason::NoImporter, ErrorCode::Unsupported,
                         AssetDiagnosticCode::UnsupportedSourceFormat);
        return Result<void>::Success();
    }

    StringBuilder<ImportNameInlineBytes> cleaned(allocator_);
    if (auto clean = AppendCleanNameComponent(StemOf(FileNameOf(file)),
                                              AssetBrowserImportNamePrefix, cleaned);
        !clean) {
        if (clean.Error() != ErrorCode::InvalidArgument) {
            return Result<void>::Failure(clean.Error());
        }

        AddImportFailure(file, AssetBrowserImportFailureReason::InvalidName,
                         ErrorCode::InvalidArgument, AssetDiagnosticCode::InvalidPath);
        return Result<void>::Success();
    }

    // 64 byte를 넘으면 code point 경계에서 자른다(23장 STD52 — 해시 접미는 교환 경로만).
    const StringView name =
        cleaned.View().SliceBytes(0, CodePointPrefix(cleaned.View(), MaxNameComponentBytes));
    DuplicateNameSequence names(name);
    String candidate(allocator_);
    String text(allocator_);
    for (uint32 attempt = 0; attempt < MaxDuplicateNameAttempts; ++attempt) {
        if (auto next = names.Next(candidate); !next) {
            return next;
        }

        if (!text.TryAssign(folder) || !text.TryAppend("/") || !text.TryAppend(candidate.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto parsed = ParseLogicalPath(allocator_, text.View());
        if (!parsed) {
            if (parsed.Error() != ErrorCode::InvalidArgument) {
                return Result<void>::Failure(parsed.Error());
            }

            break;
        }

        // 같은 일괄에서 이미 고른 이름(비교 키)이면 다음 후보다(UE MakeUniqueObjectName).
        bool taken = false;
        for (const AssetBrowserImportItem& planned : imports_) {
            taken = taken || planned.key.View() == parsed.Value().Key();
        }

        if (taken) {
            continue;
        }

        AssetBrowserImportItem item(allocator_);
        if (!item.source.TryAssign(file) || !item.target.TryAssign(parsed.Value().Text()) ||
            !item.key.TryAssign(parsed.Value().Key())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        item.importerId = importer->Info().id;
        return imports_.TryPushBack(rocks::Move(item));
    }

    AddImportFailure(file, AssetBrowserImportFailureReason::InvalidName, ErrorCode::InvalidArgument,
                     AssetDiagnosticCode::InvalidPath);
    return Result<void>::Success();
}

void AssetBrowserActions::RunImports() noexcept {
    // 물음 콜백이 그 자리에서 답했으면(대화상자를 못 연 prompter) 도는 바퀴가 이어 돈다(23.9절 1 —
    // 다시 들어가 두 번째 작업을 열거나 작업 안에서 결과 대화상자를 열지 않게).
    if (importRunning_) {
        importResumePending_ = true;
        return;
    }

    importRunning_ = true;
    {
        // 기다림 없이 도는 이 바퀴의 진행 창이다(23.9절 1 — 물음 대화상자와 겹치지 않게 바퀴마다).
        // 물음 직전에 취소됐으면 남은 파일을 건너뛰므로 작업을 열지 않는다.
        const usize count = imports_.Size();
        AssetBrowserImportProgress progress(AssetBrowserActionKind::Import, count,
                                            importCancelRequested_ ? count : next_,
                                            importProgressWarned_);
        while (next_ < count) {
            if (importCancelRequested_ || progress.IsCancellationRequested()) {
                importCancelRequested_ = false;
                progress.MarkCancelled();
                AdvanceImports(ImportStep::Cancel);
                break;
            }

            progress.EnterItem(StemOf(FileNameOf(imports_[next_].source.View())));
            const ImportStep step = StartImport();
            if (step == ImportStep::Wait) {
                // 콜백이 그 자리에서 답해 이미 다음으로 넘겼다.
                if (importResumePending_) {
                    importResumePending_ = false;
                    progress.FinishItem();
                    continue;
                }

                // 물음이 열리기 직전 Cancel은 답한 파일 뒤에 건너뛴다(23.9절 3).
                if (progress.IsCancellationRequested()) {
                    importCancelRequested_ = true;
                    progress.MarkCancelled();
                }

                importRunning_ = false;
                return;
            }

            progress.FinishItem();
            AdvanceImports(step);
        }
    }

    importRunning_ = false;
    // 결과 대화상자는 진행 작업을 끝낸 뒤 연다(23.9절 1).
    FinishImports();
}

void AssetBrowserActions::AdvanceImports(ImportStep step) noexcept {
    if (step != ImportStep::Cancel) {
        ++next_;
        return;
    }

    // 지금 파일과 그 뒤를 건너뛴다(이미 한 것은 남는다 — 23장 STD53).
    Log::Info(LogAssetBrowser, "The import was canceled; {Count} remaining file(s) were skipped",
              imports_.Size() - next_);
    next_ = imports_.Size();
}

void AssetBrowserActions::ResumeImports(ImportStep step) noexcept {
    if (step == ImportStep::Wait) {
        return;
    }

    AdvanceImports(step);
    RunImports();
}

AssetBrowserActions::ImportStep AssetBrowserActions::StartImport() noexcept {
    const AssetBrowserImportItem& item = imports_[next_];
    auto target = ParseLogicalPath(allocator_, item.target.View());
    if (!target) {
        AddImportFailure(item.source.View(), AssetBrowserImportFailureReason::InvalidName,
                         target.Error(), AssetDiagnosticCode::InvalidPath);
        return ImportStep::Advance;
    }

    // 색인 에셋이 아니면 Keep Both 길이다(비었으면 그 경로 그대로, 별칭·디스크·새 패키지 점유면
    // 고유 이름 — 23장 STD53).
    auto entry = session_.Service().Index().FindByPath(target.Value());
    if (!entry) {
        if (entry.Error() == ErrorCode::NotFound) {
            return ApplyImport(AssetBrowserImportChoice::KeepBoth);
        }

        AddImportFailure(item.source.View(), AssetBrowserImportFailureReason::Failed, entry.Error(),
                         entry.Error() == ErrorCode::AlreadyExists
                             ? AssetDiagnosticCode::DuplicatePath
                             : AssetDiagnosticCode::None);
        return ImportStep::Advance;
    }

    // 같은 임포터의 소유 기록이면 Overwrite 갈래다(색인 요약 — 디스크를 읽지 않는다).
    const AssetIndexEntry& found = *entry.Value();
    const bool overwrite = found.importRecord.present && found.importRecord.owner == found.id &&
                           found.importRecord.importerId == item.importerId;
    const bool remembered =
        allSet_ && (allChoice_ == AssetBrowserImportChoice::KeepBoth ||
                    allChoice_ == AssetBrowserImportChoice::Skip || allOverwrite_ == overwrite);
    if (remembered) {
        return ApplyImport(allChoice_);
    }

    prompter_.ResolveImportConflict(
        {.path = item.target.View(),
         .source = item.source.View(),
         .overwrite = overwrite,
         .more = next_ + 1 < imports_.Size()},
        AssetBrowserPrompter::ImportConflictCallback::CreateWeakLambda(
            token_, [this, overwrite](AssetBrowserImportAnswer answer) noexcept {
                // 첫 단추는 갈래가 정한다(Overwrite·Replace를 바꿔 답해도 보인 단추대로).
                AssetBrowserImportChoice choice = answer.choice;
                if (choice == AssetBrowserImportChoice::Overwrite ||
                    choice == AssetBrowserImportChoice::Replace) {
                    choice = overwrite ? AssetBrowserImportChoice::Overwrite
                                       : AssetBrowserImportChoice::Replace;
                }

                if (answer.applyToAll && choice != AssetBrowserImportChoice::Cancel) {
                    allSet_ = true;
                    allChoice_ = choice;
                    allOverwrite_ = overwrite;
                }

                ResumeImports(ApplyImport(choice));
            }));
    return ImportStep::Wait;
}

AssetBrowserActions::ImportStep
AssetBrowserActions::ApplyImport(AssetBrowserImportChoice choice) noexcept {
    const AssetBrowserImportItem& item = imports_[next_];
    const StringView source = item.source.View();
    switch (choice) {
    case AssetBrowserImportChoice::Skip:
        Log::Info(LogAssetBrowser, "Skipped importing '{Source}'; '{Path}' already exists", source,
                  item.target.View());
        return ImportStep::Advance;
    case AssetBrowserImportChoice::Cancel:
        return ImportStep::Cancel;
    case AssetBrowserImportChoice::Overwrite: {
        // 새 원본으로 제자리 재임포트다(id·참조 유지, 기록 없음 — 23장 STD51).
        auto reimported =
            session_.Reimport(item.target.View(), source, DiscardsChanges(mode_), report_);
        if (!reimported) {
            return HandleImportRefusal(reimported.Error(), source, choice);
        }

        result_.changed = true;
        LogImportWarnings(source);
        Log::Info(LogAssetBrowser, "Reimported '{Path}' from '{Source}'", report_.path.View(),
                  source);
        if (!AddSelect(report_.path.View())) {
            Log::Warning(LogAssetBrowser, "The reimported asset '{Path}' could not be selected",
                         report_.path.View());
        }

        return ImportStep::Advance;
    }
    case AssetBrowserImportChoice::Replace:
        break;
    case AssetBrowserImportChoice::KeepBoth: {
        // 이 일괄의 다른 계획 경로는 비워 둔다(곧 쓸 이름 — 23.4절 세부 3).
        Array<StringView> reserved(allocator_);
        if (auto sized = reserved.TryReserve(imports_.Size()); !sized) {
            AddImportFailure(source, AssetBrowserImportFailureReason::Failed, sized.Error(),
                             AssetDiagnosticCode::None);
            return ImportStep::Advance;
        }

        for (usize at = 0; at < imports_.Size(); ++at) {
            if (at != next_) {
                (void)reserved.TryPushBack(imports_[at].key.View());
            }
        }

        String free(allocator_);
        if (auto found = session_.FindFreePath(item.target.View(), reserved.View(), free, report_);
            !found) {
            AddImportFailure(source, found.Error());
            return ImportStep::Advance;
        }

        if (free.View() != item.target.View()) {
            Log::Info(LogAssetBrowser, "'{Path}' is taken; importing '{Source}' as '{New}'",
                      item.target.View(), source, free.View());
        }

        if (auto imported = ImportAt(free.View()); !imported) {
            AddImportFailure(source, imported.Error());
        }

        return ImportStep::Advance;
    }
    }

    // Replace: 옛 에셋을 휴지통으로 보내고(같은 묶음 — 되돌리기 하나) 같은 경로에 새로 임포트한다.
    // 참조자 등으로 삭제가 거부되면 새 임포트를 하지 않는다(23장 STD53).
    const AssetDeleteMode mode =
        DiscardsChanges(mode_) ? AssetDeleteMode::DiscardChanges : AssetDeleteMode::Normal;
    auto deleted = session_.Delete(item.target.View(), mode, report_);
    if (!deleted) {
        return HandleImportRefusal(deleted.Error(), source, choice);
    }

    result_.changed = true;
    const bool recorded = report_.recorded;
    String trash(allocator_);
    if (!trash.TryAssign(report_.trashFile.View())) {
        Log::Warning(LogAssetBrowser, "The trash path of the replaced asset '{Path}' is not kept",
                     item.target.View());
    }

    auto imported = ImportAt(item.target.View());
    if (imported) {
        return ImportStep::Advance;
    }

    // 새 임포트가 실패하면 옛 에셋을 되살리고 그 삭제 단계를 대기 기록에서 뺀다(옛 에셋만 사라지지
    // 않게). 실패 줄은 새 임포트의 사유다.
    const bool locked = imported.Error() == ErrorCode::Busy && !report_.unsavedEdits &&
                        report_.diagnostic.code == AssetDiagnosticCode::None;
    const AssetBrowserImportFailureReason reason =
        locked ? AssetBrowserImportFailureReason::Locked : AssetBrowserImportFailureReason::Failed;
    const AssetDiagnosticCode diagnostic = report_.diagnostic.code;
    if (!recorded) {
        // 휴지통 파일이 있는데 단계가 기록되지 않았으면(기록 할당 실패) 되살릴 길이 없으니 휴지통
        // 경로를 알린다. 휴지통 파일도 없으면 되살릴 것이 없다.
        if (!trash.IsEmpty()) {
            Log::Error(LogAssetBrowser,
                       "The import of '{Source}' failed and the replaced asset '{Path}' was not "
                       "recorded for undo; it stays in the trash at '{Trash}'",
                       source, item.target.View(), trash.View());
            AddImportFailure(source, AssetBrowserImportFailureReason::LeftInTrash, imported.Error(),
                             diagnostic, trash.View());
            return ImportStep::Advance;
        }

        Log::Warning(LogAssetBrowser,
                     "The import of '{Source}' failed and the replaced asset '{Path}' left nothing "
                     "to restore",
                     source, item.target.View());
        AddImportFailure(source, reason, imported.Error(), diagnostic);
        return ImportStep::Advance;
    }

    if (auto reverted = session_.RevertGroupStep(report_); !reverted) {
        Log::Error(LogAssetBrowser,
                   "The import of '{Source}' failed and the replaced asset '{Path}' could not be "
                   "restored ({Error}); it stays in the trash at '{Trash}'",
                   source, item.target.View(), ErrorCodeName(reverted.Error()), trash.View());
        AddImportFailure(source, AssetBrowserImportFailureReason::LeftInTrash, imported.Error(),
                         diagnostic, trash.View());
        return ImportStep::Advance;
    }

    Log::Info(LogAssetBrowser,
              "The import of '{Source}' failed; the replaced asset '{Path}' was restored", source,
              item.target.View());
    AddImportFailure(source, reason, imported.Error(), diagnostic);
    return ImportStep::Advance;
}

Result<void> AssetBrowserActions::ImportAt(StringView target) noexcept {
    const StringView source = imports_[next_].source.View();
    if (auto imported = session_.Import(source, target, report_); !imported) {
        return imported;
    }

    result_.changed = true;
    LogImportWarnings(source);
    Log::Info(LogAssetBrowser, "Imported '{Source}' to '{Path}'", source, report_.path.View());
    if (!AddSelect(report_.path.View())) {
        Log::Warning(LogAssetBrowser, "The imported asset '{Path}' could not be selected",
                     report_.path.View());
    }

    return Result<void>::Success();
}

AssetBrowserActions::ImportStep
AssetBrowserActions::HandleImportRefusal(ErrorCode error, StringView source,
                                         AssetBrowserImportChoice choice) noexcept {
    // 세션은 거부 전에 아무것도 닫지 않는다 — 버리기를 한 번 묻고 예면 다시 한다(23.4절 세부 5).
    if (report_.unsavedEdits && !DiscardsChanges(mode_) && !discardAsked_) {
        discardAsked_ = true;
        prompter_.ConfirmDiscard(
            1, AssetBrowserPrompter::ConfirmCallback::CreateWeakLambda(
                   token_, [this, choice](bool discard) noexcept {
                       if (discard) {
                           mode_ = AssetDeleteMode::DiscardChanges;
                       }

                       const bool reimport = action_ == AssetBrowserActionKind::Reimport;
                       if (!discard) {
                           const StringView declined =
                               reimport ? paths_[next_].View() : imports_[next_].source.View();
                           AddImportFailure(declined, AssetBrowserImportFailureReason::UnsavedEdits,
                                            ErrorCode::Busy, AssetDiagnosticCode::None);
                       }

                       if (reimport) {
                           // 예면 그 에셋을 여기서 다시 재임포트한다(바퀴 머리의 취소 확인이 답한
                           // 에셋까지 건너뛰지 않게 — 23.9절 3). 이미 물었으므로 다시 기다리지
                           // 않는다.
                           if (discard && !ReimportCurrent()) {
                               Log::Error(LogAssetBrowser,
                                          "The reimport waited again after discarding edits of "
                                          "'{Path}'",
                                          paths_[next_].View());
                           }

                           ++next_;
                           RunReimports();
                           return;
                       }

                       ResumeImports(discard ? ApplyImport(choice) : ImportStep::Advance);
                   }));
        return ImportStep::Wait;
    }

    if (report_.unsavedEdits) {
        AddImportFailure(source, AssetBrowserImportFailureReason::UnsavedEdits, error,
                         AssetDiagnosticCode::None);
        return ImportStep::Advance;
    }

    AddImportFailure(source, error);
    return ImportStep::Advance;
}

void AssetBrowserActions::AddImportFailure(StringView source, ErrorCode error) noexcept {
    // 쓰기 잠금(BeginWrite)의 Busy는 진단도 편집 표지도 없다(Classify와 같다).
    const bool locked = error == ErrorCode::Busy && !report_.unsavedEdits &&
                        report_.diagnostic.code == AssetDiagnosticCode::None;
    AddImportFailure(source,
                     locked ? AssetBrowserImportFailureReason::Locked
                            : AssetBrowserImportFailureReason::Failed,
                     error, report_.diagnostic.code);
}

void AssetBrowserActions::AddImportFailure(StringView source,
                                           AssetBrowserImportFailureReason reason, ErrorCode error,
                                           AssetDiagnosticCode diagnostic,
                                           StringView detail) noexcept {
    Log::Warning(
        LogAssetBrowser,
        "The Asset Browser could not {Action} '{Source}' ({Reason}: {Error}, {Diagnostic})",
        action_ == AssetBrowserActionKind::Reimport ? StringView("reimport") : StringView("import"),
        source, ReasonName(reason), ErrorCodeName(error),
        StringView(AssetDiagnosticName(diagnostic)));
    AssetBrowserImportFailure failure(allocator_);
    failure.reason = reason;
    failure.error = error;
    failure.diagnostic = diagnostic;
    if (!failure.source.TryAssign(source) || !failure.detail.TryAssign(detail) ||
        !importFailures_.TryPushBack(rocks::Move(failure))) {
        Log::Warning(LogAssetBrowser, "The failure of '{Source}' could not be listed", source);
    }
}

void AssetBrowserActions::LogImportWarnings(StringView source) noexcept {
    for (const EditorWarning& warning : report_.warnings) {
        // 원본 루트 밖 원본은 탐색기에서 넣는 보통 경우다(23장 STD56 — Info).
        if (warning.diagnostic.code == AssetDiagnosticCode::AbsoluteSourcePath) {
            Log::Info(LogAssetBrowser,
                      "'{Source}' is outside the project source folders; its import record keeps "
                      "the absolute path",
                      source);
            continue;
        }

        Log::Warning(LogAssetBrowser, "The import of '{Source}' reported {Code} ('{Text}')", source,
                     StringView(AssetDiagnosticName(warning.diagnostic.code)), warning.Text());
    }
}

void AssetBrowserActions::FinishImports() noexcept {
    // 물음 답 Cancel로 끝났으면 바퀴가 기억한 취소 요청이 남을 수 있다.
    importCancelRequested_ = false;
    if (!importFailures_.IsEmpty()) {
        const usize count = importFailures_.Size();
        const usize shown =
            count < AssetBrowserReferencerListLimit ? count : AssetBrowserReferencerListLimit;
        prompter_.ShowImportFailures(
            {.action = action_,
             .failures = Span<const AssetBrowserImportFailure>(importFailures_.Data(), shown),
             .hidden = count - shown});
    }

    Finish();
}

Result<void> AssetBrowserActions::Reimport(Span<const StringView> paths,
                                           DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Reimport, rocks::Move(onDone)); !begun) {
        return begun;
    }

    if (auto copied = CopyPaths(paths); !copied) {
        Fail(copied.Error(), paths.IsEmpty() ? StringView() : paths[0]);
        return Result<void>::Success();
    }

    RunReimports();
    return Result<void>::Success();
}

Result<void> AssetBrowserActions::ReimportWithFile(StringView path, StringView file,
                                                   DoneCallback&& onDone) noexcept {
    if (auto begun = Begin(AssetBrowserActionKind::Reimport, rocks::Move(onDone)); !begun) {
        return begun;
    }

    const StringView one[] = {path};
    auto copied = CopyPaths(one);
    if (!copied || !reimportFile_.TryAssign(file)) {
        Fail(copied ? ErrorCode::OutOfMemory : copied.Error(), path);
        return Result<void>::Success();
    }

    RunReimports();
    return Result<void>::Success();
}

void AssetBrowserActions::RunReimports() noexcept {
    // 재임포트는 기록하지 않으므로 묶음을 열지 않는다(23.4절 세부 7). 진행 창은 임포트와 같다
    // (23.9절 — 바퀴마다, 파일 사이 취소, 그 자리 답은 도는 바퀴가 이어 돈다).
    if (importRunning_) {
        importResumePending_ = true;
        return;
    }

    importRunning_ = true;
    {
        const usize count = paths_.Size();
        AssetBrowserImportProgress progress(AssetBrowserActionKind::Reimport, count,
                                            importCancelRequested_ ? count : next_,
                                            importProgressWarned_);
        while (next_ < count) {
            if (importCancelRequested_ || progress.IsCancellationRequested()) {
                importCancelRequested_ = false;
                progress.MarkCancelled();
                Log::Info(LogAssetBrowser,
                          "The reimport was canceled; {Count} remaining asset(s) were skipped",
                          count - next_);
                next_ = count;
                break;
            }

            progress.EnterItem(FileNameOf(paths_[next_].View()));
            const bool waiting = !ReimportCurrent();
            if (waiting) {
                // 콜백이 그 자리에서 답해 이미 다음으로 넘겼다.
                if (importResumePending_) {
                    importResumePending_ = false;
                    progress.FinishItem();
                    continue;
                }

                if (progress.IsCancellationRequested()) {
                    importCancelRequested_ = true;
                    progress.MarkCancelled();
                }

                importRunning_ = false;
                return;
            }

            progress.FinishItem();
            ++next_;
        }
    }

    importRunning_ = false;
    FinishImports();
}

bool AssetBrowserActions::ReimportCurrent() noexcept {
    const StringView path = paths_[next_].View();
    auto reimported =
        session_.Reimport(path, reimportFile_.View(), DiscardsChanges(mode_), report_);
    if (reimported) {
        result_.changed = true;
        LogImportWarnings(reimportFile_.IsEmpty() ? path : reimportFile_.View());
        if (reimportFile_.IsEmpty()) {
            Log::Info(LogAssetBrowser, "Reimported '{Path}'", report_.path.View());
        } else {
            Log::Info(LogAssetBrowser, "Reimported '{Path}' from '{Source}'", report_.path.View(),
                      reimportFile_.View());
        }

        if (!AddSelect(report_.path.View())) {
            Log::Warning(LogAssetBrowser, "The reimported asset '{Path}' could not be selected",
                         report_.path.View());
        }

        return true;
    }

    return HandleImportRefusal(reimported.Error(), path, AssetBrowserImportChoice::Overwrite) !=
           ImportStep::Wait;
}

} // namespace rocks::editor
