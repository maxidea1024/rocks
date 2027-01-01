#include "EditorAssetImportSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>
#include <ReflectionText/TextDiagnostics.h>

// 에디터 에셋 세션의 임포트·재임포트다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD51·
// 23.3절 4). 순서: 쓰기 구간 → 임포터 선택(번역기 → 확장자) → 서비스 → 기록.
namespace rocks::editor {

namespace {

// OS 경로의 마지막 확장자(점 없음)다. 파일 이름에 점이 없으면 빈 view다.
StringView FileExtension(StringView file) noexcept {
    const char* data = file.Data();
    for (usize at = file.ByteCount(); at > 0; --at) {
        const char character = data[at - 1];
        if (character == '/' || character == '\\') {
            return StringView();
        }

        if (character == '.') {
            return file.SliceBytes(at, file.ByteCount() - at);
        }
    }

    return StringView();
}

bool Contains(Span<const AssetId> ids, AssetId id) noexcept {
    for (const AssetId& each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<LogicalPath> ParseImportPath(const ProjectLayout& layout, StringView text,
                                    AssetOperationReport& report) noexcept {
    auto path = layout.ParsePath(text);
    if (!path && path.Error() == ErrorCode::InvalidArgument) {
        report.diagnostic.code = AssetDiagnosticCode::InvalidPath;
    }

    return path;
}

Result<void> TakeImportResult(AssetImportResult& result, AssetOperationReport& report,
                              Array<AssetId>* ids) noexcept {
    report.id = result.id;
    if (auto assigned = report.path.TryAssign(result.path.View()); !assigned) {
        return assigned;
    }

    const usize count = 1 + result.outputs.Size() + result.companions.Size();
    if (auto reserved = report.imported.TryReserve(count); !reserved) {
        return reserved;
    }

    if (ids != nullptr) {
        if (auto reserved = ids->TryReserve(count); !reserved) {
            return reserved;
        }

        (void)ids->TryPushBack(result.id);
    }

    (void)report.imported.TryPushBack(rocks::Move(result.path));
    const auto take = [&](Array<AssetImportOutput>& outputs) noexcept {
        for (AssetImportOutput& output : outputs) {
            if (ids != nullptr) {
                (void)ids->TryPushBack(output.id);
            }

            (void)report.imported.TryPushBack(rocks::Move(output.path));
        }
    };
    take(result.outputs);
    take(result.companions);
    report.companionCount = result.companions.Size();
    return Result<void>::Success();
}

Result<void> EditorAssetSession::ChooseImporter(StringView sourceFile,
                                                AssetImportTranslation& translation,
                                                StringView& importer) noexcept {
    importer = StringView();
    if (translator_.translate != nullptr) {
        const AssetImportSourceInput sources[] = {{DefaultImportSourceRole, sourceFile}};
        auto translated = translator_.translate(translator_.state, *allocator_, {}, sources,
                                                StringView(), translation);
        if (!translated) {
            return Result<void>::Failure(translated.Error());
        }

        // 예약 인자 없는 번역은 사용법 위반이 없다 — 거짓이면 번역기 계약 위반이다.
        if (!translated.Value()) {
            Log::Error(LogEditorBackend,
                       "The import translator rejected '{Source}' without reserved arguments",
                       sourceFile);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        importer = translation.importer;
    }

    return Result<void>::Success();
}

const AssetImporter* EditorAssetSession::FindImporter(StringView sourceFile) noexcept {
    AssetImportPreview preview(*allocator_);
    // 실패해도 확장자의 임포터는 정해져 있을 수 있다(고를 수 없으면 null이다).
    (void)PreviewImport(sourceFile, preview);
    return preview.importer;
}

Result<void> EditorAssetSession::PreviewImport(StringView sourceFile,
                                               AssetImportPreview& out) noexcept {
    out = AssetImportPreview(*allocator_);
    if (!CanImport()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    AssetImportTranslation translation(*allocator_);
    StringView importer;
    if (auto chosen = ChooseImporter(sourceFile, translation, importer); !chosen) {
        Log::Warning(LogEditorBackend, "No importer could be chosen for '{Source}' ({Error})",
                     sourceFile, ErrorCodeName(chosen.Error()));
        return chosen;
    }

    if (importer.IsEmpty()) {
        return service_->PreviewImport(sourceFile, out);
    }

    out.importer = importers_->FindByName(importer);
    return out.importer != nullptr ? Result<void>::Success()
                                   : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void>
EditorAssetSession::PreviewImportOptions(StringView sourceFile, AssetImporter& importer,
                                         Span<const AssetImportNumberedFile> numberedFiles,
                                         AssetImportOptionPreview& out,
                                         AssetOperationReport& report) noexcept {
    report.Clear();
    if (!CanImport()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return service_->PreviewImportOptions(sourceFile, importer, numberedFiles, out,
                                          &report.diagnostic);
}

bool EditorAssetSession::ReimportReportsProgress(StringView path) const noexcept {
    if (!CanImport()) {
        return false;
    }

    auto target = ParseLogicalPath(*allocator_, path);
    if (!target) {
        return false;
    }

    auto entry = service_->Index().FindByPath(target.Value());
    if (!entry || !entry.Value()->importRecord.present) {
        return false;
    }

    const AssetImporter* importer = importers_->FindById(entry.Value()->importRecord.importerId);
    return importer != nullptr && importer->Info().reportsProgress;
}

Result<void> EditorAssetSession::Import(StringView sourceFile, StringView targetPath,
                                        const EditorImportChoice& choice,
                                        AssetOperationReport& report) noexcept {
    report.Clear();
    if (!CanImport()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = ParseImportPath(layout_, targetPath, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    // 엔진 콘텐츠에는 임포트하지 않는다(STD52 — 명령 도구로).
    if (!IsEditableContentMount(layout_, layout_.MountOf(target.Value()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetImportTranslation translation(*allocator_);
    StringView importer = choice.importer;
    if (importer.IsEmpty()) {
        if (auto chosen = ChooseImporter(sourceFile, translation, importer); !chosen) {
            return chosen;
        }
    }

    // 번역기가 고르지 않으면 이름을 주지 않는다 — 서비스가 확장자와 파일 내용으로 고른다
    // (Docs/Design/MeshEditor 10.12절 7).
    if (const StringView extension = FileExtension(sourceFile);
        importer.IsEmpty() &&
        (extension.IsEmpty() || importers_->FindByExtension(extension) == nullptr)) {
        report.diagnostic.code = AssetDiagnosticCode::UnsupportedSourceFormat;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const AssetImportSourceInput single[] = {{DefaultImportSourceRole, sourceFile}};
    const Span<const AssetImportSourceInput> sources =
        translation.sources.IsEmpty() ? Span<const AssetImportSourceInput>(single)
                                      : translation.sources.View();
    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    reflection_text::TextDiagnostics diagnostics(*allocator_);
    AssetImportResult result(*allocator_);
    if (auto imported = service_->Import(
            scope.Value().Lock(), target.Value().Text(), sources, importer,
            choice.options.IsEmpty() ? translation.options.View() : choice.options, diagnostics,
            result, &report.warnings, &report.diagnostic, {}, choice.reservedKeys);
        !imported) {
        return imported;
    }

    // 결과 옮기기가 할당에 실패해도 임포트는 끝났다 — 기록 없이 성공으로 두고 Warning을 남긴다.
    Array<AssetId> ids(*allocator_);
    if (auto taken = TakeImportResult(result, report, &ids); !taken) {
        Log::Warning(LogEditorBackend,
                     "The import of '{Source}' succeeded but its result could not be recorded "
                     "for undo ({Error})",
                     sourceFile, ErrorCodeName(taken.Error()));
        return Result<void>::Success();
    }

    RecordImport(sourceFile, ids.View(), report);
    return Result<void>::Success();
}

Result<void> EditorAssetSession::CollectReimportPackages(AssetId owner,
                                                         Array<AssetId>& ids) noexcept {
    // 주 출력, 그 기록의 출력, 같은 owner의 참조 기록 항목(고아 입양 대상 포함).
    ids.Clear();
    if (auto pushed = ids.TryPushBack(owner); !pushed) {
        return pushed;
    }

    if (auto entry = service_->Index().FindById(owner); entry) {
        for (const AssetId& output : entry.Value()->importRecord.outputs) {
            if (auto pushed = ids.TryPushBack(output); !pushed) {
                return pushed;
            }
        }
    }

    Array<const AssetIndexEntry*> owned(*allocator_);
    if (auto listed = service_->Index().FindByOwner(owner, owned); !listed) {
        return listed;
    }

    for (const AssetIndexEntry* entry : owned) {
        if (auto pushed = ids.TryPushBack(entry->id); !pushed) {
            return pushed;
        }
    }

    // 주 출력을 EditorOnly로 참조하는 열린 dirty 패키지는 서비스 원소 재임포트 전파가 Busy로
    // 거부한다 — 같은 dirty 검사·닫기에 넣는다(개정 5).
    Array<const AssetIndexEntry*> editorOnly(*allocator_);
    if (auto listed = service_->Index().Referencers(
            owner, DependencyKindBit(PackageDependencyKind::EditorOnly), editorOnly);
        !listed) {
        return listed;
    }

    for (const AssetIndexEntry* entry : editorOnly) {
        const EditorPackageInfo* info = Packages().Find(entry->id);
        if (info != nullptr && info->dirty) {
            if (auto pushed = ids.TryPushBack(entry->id); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> EditorAssetSession::FindOutsideReferencer(Span<const AssetId> ids, AssetId& target,
                                                       AssetId& referencer) noexcept {
    Array<AssetId> referencers(*allocator_);
    for (const AssetId& id : ids) {
        if (auto listed = Packages().Referencers(id, referencers); !listed) {
            return Result<bool>::Failure(listed.Error());
        }

        for (const AssetId& each : referencers) {
            if (!Contains(ids, each)) {
                target = id;
                referencer = each;
                return Result<bool>::Success(true);
            }
        }
    }

    return Result<bool>::Success(false);
}

Result<void> EditorAssetSession::ClosePackages(Span<const AssetId> ids, bool discardChanges,
                                               AssetOperationReport& report) noexcept {
    // 하나라도 dirty인데 버리지 않으면 아무것도 닫지 않고 거부한다(일부만 닫지 않는다).
    for (const AssetId& id : ids) {
        const EditorPackageInfo* info = Packages().Find(id);
        if (info != nullptr && info->dirty && !discardChanges) {
            report.id = id;
            report.unsavedEdits = true;
            if (auto entry = service_->Index().FindById(id); entry) {
                (void)report.path.TryAssign(entry.Value()->path.View());
            }

            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    // ids 밖의 열린 패키지가 가리키면 닫을 수 없다. 하나도 닫기 전에 본다.
    AssetId target{};
    AssetId referencer{};
    auto outside = FindOutsideReferencer(ids, target, referencer);
    if (!outside) {
        return Result<void>::Failure(outside.Error());
    }

    if (outside.Value()) {
        report.id = target;
        report.diagnostic.code = AssetDiagnosticCode::ReferencedBy;
        report.diagnostic.error = ErrorCode::Busy;
        report.diagnostic.asset = target;
        report.diagnostic.related = referencer;
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 가리키는 쪽부터 닫는다. 주 출력이 추가 출력을 가리키고 독립 에셋이 주 출력을 가리키므로 ids의
    // 차례로는 닫을 수 없다.
    while (true) {
        auto next = NextToClose(ids);
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        const AssetId id = next.Value();
        const EditorPackageInfo* info = Packages().Find(id);
        if (info == nullptr) {
            return Result<void>::Success();
        }

        const bool dirty = info->dirty;
        if (closer_ != nullptr) {
            if (auto closed = closer_->ClosePackage(id, discardChanges); !closed) {
                report.id = id;
                return closed;
            }

            if (Packages().Find(id) != nullptr) {
                Log::Error(LogEditorBackend,
                           "The asset package closer reported success but the package is still "
                           "open; the reimport is refused");
                report.id = id;
                return Result<void>::Failure(ErrorCode::Busy);
            }
        } else if (auto closed = Packages().Close(id, &report.diagnostic); !closed) {
            report.id = id;
            return closed;
        }

        report.closedPackage = true;
        report.discardedEdits = report.discardedEdits || dirty;
    }
}

Result<AssetId> EditorAssetSession::NextToClose(Span<const AssetId> ids) noexcept {
    AssetId blocked;
    for (const AssetId& id : ids) {
        if (Packages().Find(id) == nullptr) {
            continue;
        }

        auto incoming = Packages().IncomingReferences(id, nullptr);
        if (!incoming) {
            return Result<AssetId>::Failure(incoming.Error());
        }

        if (incoming.Value() == 0) {
            return Result<AssetId>::Success(id);
        }

        blocked = blocked.IsNull() ? id : blocked;
    }

    return Result<AssetId>::Success(blocked);
}

Result<void> EditorAssetSession::Reimport(StringView path, StringView newSource,
                                          Span<const reflection_text::TextAssignment> options,
                                          bool discardChanges,
                                          AssetOperationReport& report) noexcept {
    report.Clear();
    if (!CanImport()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = ParseImportPath(layout_, path, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    // 서비스가 거부할 재임포트를 먼저 보고(편집을 버리지 않게), 열린 출력을 닫는다(서비스는 열린
    // 출력을 Busy로 거부한다). 색인에 없거나 같은 경로 키 둘이면 서비스가 진단한다.
    if (auto entry = service_->Index().FindByPath(target.Value()); entry) {
        Array<AssetId> ids(*allocator_);
        if (auto collected = CollectReimportPackages(entry.Value()->id, ids); !collected) {
            return collected;
        }

        // 다른 열린 패키지가 가리켜 닫을 수 없으면 열린 채 한다(Docs/Design/Font 14.6절 4). 그
        // 함수가 메모리의 기록으로 앞검사를 하므로 파일의 기록을 보는 CheckReimportable보다
        // 먼저 가른다: 저장하지 않은 재임포트가 원본을 바꿨으면 파일의 원본은 없어도 된다.
        if (reimportEditing_ != nullptr) {
            AssetId pointed{};
            AssetId referencer{};
            auto outside = FindOutsideReferencer(ids.View(), pointed, referencer);
            if (!outside) {
                return Result<void>::Failure(outside.Error());
            }

            if (outside.Value()) {
                auto reimported = ReimportOpen(path, newSource, options, *reimportEditing_, report);
                report.keptOpen = reimported.IsOk();
                return reimported;
            }
        }

        if (auto checked = CheckReimportable(*entry.Value(), newSource, report); !checked) {
            return checked;
        }

        if (auto closed = ClosePackages(ids.View(), discardChanges, report); !closed) {
            return closed;
        }
    }

    // 새 원본은 역할 없는 원본 하나다(`--source=` — 원본 바꾸기면 유일한 고정 역할).
    const AssetImportSourceInput replacement[] = {{StringView(), newSource}};
    const bool replace = !newSource.IsEmpty();
    reflection_text::TextDiagnostics diagnostics(*allocator_);
    AssetImportResult result(*allocator_);
    if (auto reimported = service_->Reimport(
            scope.Value().Lock(), target.Value().Text(),
            replace ? Span<const AssetImportSourceInput>(replacement)
                    : Span<const AssetImportSourceInput>(),
            options, diagnostics, result, &report.warnings, &report.diagnostic, replace);
        !reimported) {
        // 사전 검사 뒤 열린 dirty 패키지가 막았으면(진단 없는 Busy) 편집 버리기를 물을 수 있게
        // 알린다(쓰기 잠금으로 오분류하지 않게).
        const AssetId blocker = report.diagnostic.asset;
        if (reimported.Error() == ErrorCode::Busy &&
            report.diagnostic.code == AssetDiagnosticCode::None && !blocker.IsNull()) {
            if (const EditorPackageInfo* info = Packages().Find(blocker);
                info != nullptr && info->dirty) {
                report.id = blocker;
                report.unsavedEdits = true;
            }
        }

        return reimported;
    }

    if (auto taken = TakeImportResult(result, report, nullptr); !taken) {
        Log::Warning(LogEditorBackend,
                     "The reimport of '{Path}' succeeded but its result could not be reported "
                     "({Error})",
                     target.Value().Text(), ErrorCodeName(taken.Error()));
    }

    return Result<void>::Success();
}

bool EditorAssetSession::CanImportInto(StringView path) const noexcept {
    if (!CanImport()) {
        return false;
    }

    auto parsed = layout_.ParsePath(path);
    if (!parsed) {
        return false;
    }

    auto entry = service_->Index().FindByPath(parsed.Value());
    return entry && entry.Value()->importRecord.IsAbsent() && !entry.Value()->readOnly &&
           !entry.Value()->duplicateId && importers_->FindFiller(entry.Value()->type) != nullptr;
}

Result<void> EditorAssetSession::CheckReimportable(const AssetIndexEntry& main,
                                                   StringView newSource,
                                                   AssetOperationReport& report) noexcept {
    const AssetId id = main.id;
    auto refuse = [&report, id](AssetDiagnosticCode code, ErrorCode error,
                                AssetId related = AssetId{}) noexcept {
        report.id = id;
        report.diagnostic.code = code;
        report.diagnostic.error = error;
        report.diagnostic.asset = id;
        report.diagnostic.related = related;
        return Result<void>::Failure(error);
    };

    // 서비스 PrepareReimport와 같은 순서·진단이다.
    if (main.duplicateId) {
        return refuse(AssetDiagnosticCode::DuplicateAssetId, ErrorCode::AlreadyExists);
    }

    if (main.readOnly) {
        return refuse(AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported);
    }

    const AssetIndexImportSummary& summary = main.importRecord;
    // 기록 없는 에셋의 첫 임포트다(Docs/Design/AssetSystem 7.1절 32).
    const AssetImporter* importer =
        summary.IsAbsent() && !newSource.IsEmpty() ? importers_->FindFiller(main.type) : nullptr;
    if (importer == nullptr) {
        if (!summary.CanReimport(id)) {
            return refuse(AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                          summary.present ? summary.owner : AssetId{});
        }

        importer = importers_->FindById(summary.importerId);
        if (importer == nullptr) {
            DescribeRefusedImporter(main.path.View(), id, report);
            return refuse(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported);
        }

        if (summary.importerVersion > importer->Info().version) {
            return refuse(AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported);
        }
    }

    // 원본이 있는지 본다(내용은 서비스가 읽는다). 새 원본은 그 파일, 아니면 기록 원본이다.
    if (!newSource.IsEmpty()) {
        bool exists = false;
        if (auto checked = files_->FileExists(newSource.Data(), newSource.ByteCount(), exists);
            !checked) {
            return refuse(AssetDiagnosticCode::InvalidSource, FileErrorCode(checked));
        }

        return exists ? Result<void>::Success()
                      : refuse(AssetDiagnosticCode::MissingSource, ErrorCode::NotFound);
    }

    AssetImportStatus status(*allocator_);
    if (auto shown = service_->ImportStatus(main.path.View(), status, nullptr, &report.diagnostic,
                                            AssetImportSourceCheck::Presence);
        !shown) {
        report.id = id;
        return shown;
    }

    for (usize index = 0; index < status.sources.Size(); ++index) {
        const AssetImportSourceStatus& source = status.sources[index];
        if (source.state == AssetDiagnosticCode::None) {
            continue;
        }

        // 미리 보는 임포터는 문서가 가리키는 파일을 지금 문서로 다시 찾는다(MeshEditor 10.12절 5).
        // 기록의 옛 파일이 없는 것은 거부할 까닭이 아니다.
        const Span<const StringView> roles = importer->Info().roles;
        if (importer->Info().inspectsSource &&
            source.role.View() != (roles.IsEmpty() ? DefaultImportSourceRole : roles[0])) {
            continue;
        }

        const ErrorCode error =
            source.error != ErrorCode::None ? source.error : ErrorCode::NotFound;
        auto refused = refuse(source.state, error);
        report.diagnostic.detail = index;
        return refused;
    }

    return Result<void>::Success();
}

Result<void> EditorAssetSession::ImportStatus(StringView path, AssetImportStatus& out,
                                              AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return service_->ImportStatus(path, out, &report.warnings, &report.diagnostic);
}

void EditorAssetSession::RecordImport(StringView source, Span<const AssetId> ids,
                                      AssetOperationReport& report) noexcept {
    Array<AssetOperationStep> steps(*allocator_);
    bool filled = static_cast<bool>(steps.TryReserve(ids.Size()));
    for (usize at = 0; filled && at < ids.Size() && at < report.imported.Size(); ++at) {
        AssetOperationStep step(*allocator_);
        step.kind = AssetOperationKind::Import;
        step.id = ids[at];
        filled = step.before.TryAssign(source) && step.after.TryAssign(report.imported[at].View());
        if (filled) {
            (void)steps.TryPushBack(rocks::Move(step));
        }
    }

    filled = filled && !steps.IsEmpty();
    if (filled && groupDepth_ != 0) {
        // 대기 기록에 모두 붙이거나 하나도 붙이지 않는다(자리를 먼저 잡는다).
        if (pending_.steps.TryReserve(pending_.steps.Size() + steps.Size())) {
            for (AssetOperationStep& step : steps) {
                (void)pending_.steps.TryPushBack(rocks::Move(step));
            }

            pending_.applied = pending_.steps.Size();
            report.recorded = true;
            return;
        }
    } else if (filled) {
        AssetOperationRecord record(*allocator_);
        record.steps = rocks::Move(steps);
        record.applied = record.steps.Size();
        if (history_.Push(rocks::Move(record))) {
            report.recorded = true;
            return;
        }
    }

    Log::Warning(LogEditorBackend,
                 "The import of '{Source}' succeeded but could not be recorded for undo", source);
}

} // namespace rocks::editor
