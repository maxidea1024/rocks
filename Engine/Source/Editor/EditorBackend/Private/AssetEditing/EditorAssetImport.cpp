#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>
#include <ReflectionText/TextDiagnostics.h>

// 에디터 에셋 세션의 임포트·재임포트다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD51·
// 23.3절 4). 순서: 쓰기 구간 → 임포터 선택(번역기 → 확장자) → 서비스 → 기록.
namespace rocks::editor {

namespace {

// text를 논리 경로로 푼다. 규칙 위반은 report 진단 InvalidPath다.
Result<LogicalPath> ParseImportPath(Allocator& allocator, StringView text,
                                    AssetOperationReport& report) noexcept {
    auto path = ParseLogicalPath(allocator, text);
    if (!path && path.Error() == ErrorCode::InvalidArgument) {
        report.diagnostic.code = AssetDiagnosticCode::InvalidPath;
    }

    return path;
}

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

// 결과의 주 출력·추가 출력을 report에 옮긴다(경로는 imported, id는 ids — 주 출력 먼저).
Result<void> TakeImportResult(AssetImportResult& result, AssetOperationReport& report,
                              Array<AssetId>* ids) noexcept {
    report.id = result.id;
    if (auto assigned = report.path.TryAssign(result.path.View()); !assigned) {
        return assigned;
    }

    if (auto reserved = report.imported.TryReserve(1 + result.outputs.Size()); !reserved) {
        return reserved;
    }

    if (ids != nullptr) {
        if (auto reserved = ids->TryReserve(1 + result.outputs.Size()); !reserved) {
            return reserved;
        }

        (void)ids->TryPushBack(result.id);
    }

    (void)report.imported.TryPushBack(rocks::Move(result.path));
    for (AssetImportOutput& output : result.outputs) {
        if (ids != nullptr) {
            (void)ids->TryPushBack(output.id);
        }

        (void)report.imported.TryPushBack(rocks::Move(output.path));
    }

    return Result<void>::Success();
}

} // namespace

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

        if (!translation.importer.IsEmpty()) {
            importer = translation.importer;
            return Result<void>::Success();
        }
    }

    const StringView extension = FileExtension(sourceFile);
    if (extension.IsEmpty()) {
        return Result<void>::Success();
    }

    if (const AssetImporter* found = importers_->FindByExtension(extension); found != nullptr) {
        importer = found->Info().name;
    }

    return Result<void>::Success();
}

const AssetImporter* EditorAssetSession::FindImporter(StringView sourceFile) noexcept {
    if (!CanImport()) {
        return nullptr;
    }

    AssetImportTranslation translation(*allocator_);
    StringView importer;
    if (auto chosen = ChooseImporter(sourceFile, translation, importer); !chosen) {
        Log::Warning(LogEditorBackend, "No importer could be chosen for '{Source}' ({Error})",
                     sourceFile, ErrorCodeName(chosen.Error()));
        return nullptr;
    }

    return importer.IsEmpty() ? nullptr : importers_->FindByName(importer);
}

Result<void> EditorAssetSession::Import(StringView sourceFile, StringView targetPath,
                                        AssetOperationReport& report) noexcept {
    report.Clear();
    if (!CanImport()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = ParseImportPath(*allocator_, targetPath, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    // 엔진 콘텐츠에는 임포트하지 않는다(STD52 — 명령 도구로).
    if (target.Value().GetMount() != AssetMount::Game) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetImportTranslation translation(*allocator_);
    StringView importer;
    if (auto chosen = ChooseImporter(sourceFile, translation, importer); !chosen) {
        return chosen;
    }

    if (importer.IsEmpty()) {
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
    if (auto imported = service_->Import(scope.Value().Lock(), target.Value().Text(), sources,
                                         importer, translation.options.View(), diagnostics, result,
                                         &report.warnings, &report.diagnostic);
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

Result<void> EditorAssetSession::CloseForReimport(AssetId owner, bool discardChanges,
                                                  AssetOperationReport& report) noexcept {
    // 닫을 후보: 주 출력, 그 기록의 출력, 같은 owner의 참조 기록 항목(고아 입양 대상 포함).
    Array<AssetId> ids(*allocator_);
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

    return ClosePackages(ids.View(), discardChanges, report);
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

    for (const AssetId& id : ids) {
        const EditorPackageInfo* info = Packages().Find(id);
        if (info == nullptr) {
            continue;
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

    return Result<void>::Success();
}

Result<void> EditorAssetSession::Reimport(StringView path, StringView newSource,
                                          bool discardChanges,
                                          AssetOperationReport& report) noexcept {
    report.Clear();
    if (!CanImport()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target = ParseImportPath(*allocator_, path, report);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    // 열린 출력을 먼저 닫는다(서비스는 열린 출력을 Busy로 거부한다). 색인에 없거나 같은 경로 키
    // 둘이면 서비스가 진단한다.
    if (auto entry = service_->Index().FindByPath(target.Value()); entry) {
        if (auto closed = CloseForReimport(entry.Value()->id, discardChanges, report); !closed) {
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
            {}, diagnostics, result, &report.warnings, &report.diagnostic, replace);
        !reimported) {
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
