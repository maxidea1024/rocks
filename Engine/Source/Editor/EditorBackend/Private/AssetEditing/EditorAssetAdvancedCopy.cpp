#include <AssetDatabase/LogicalPath.h>
#include <Base/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>

// 에디터 에셋 세션의 참조를 고쳐 쓰는 복사다(Docs/Design/AssetSystem 7.1절 26 A2k — Asset Browser
// Advanced Copy Here, Docs/Design/RocksStrata 36.3절 23). 쓰기 전에 모두 보고, 새 id를 미리 정해
// 사본끼리의 참조를 바꾸기 표로 잇고, 실패하면 만든 사본을 모두 되돌린다.
namespace rocks::editor {

namespace {

// 항목 하나의 풀어 둔 경로와 id다.
struct AdvancedCopyEntry {
    AdvancedCopyEntry(LogicalPath&& from, LogicalPath&& to) noexcept
        : source(rocks::Move(from)), target(rocks::Move(to)) {
    }

    LogicalPath source;
    LogicalPath target;
    AssetId sourceId{};
    AssetId copyId{};
};

// text를 논리 경로로 푼다. 규칙 위반은 report 진단 InvalidPath이고 report.path가 그 글이다.
Result<LogicalPath> ParseAdvancedCopyPath(Allocator& allocator, StringView text,
                                          AssetOperationReport& report) noexcept {
    auto path = ParseLogicalPath(allocator, text);
    if (!path) {
        if (path.Error() == ErrorCode::InvalidArgument) {
            report.diagnostic.code = AssetDiagnosticCode::InvalidPath;
        }

        (void)report.path.TryAssign(text);
    }

    return path;
}

} // namespace

Result<void> EditorAssetSession::AdvancedCopy(Span<const AssetCopyRequest> items,
                                              AssetOperationReport& report) noexcept {
    report.Clear();
    if (!open_ || items.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<AdvancedCopyEntry> entries(*allocator_);
    if (auto reserved = entries.TryReserve(items.Size()); !reserved) {
        return reserved;
    }

    // 1. 경로 규칙·대상 마운트·대상 겹침(쓰기 구간 밖 — 디스크를 보지 않는다).
    for (const AssetCopyRequest& item : items) {
        auto source = ParseAdvancedCopyPath(*allocator_, item.source, report);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        auto target = ParseAdvancedCopyPath(*allocator_, item.target, report);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        if (target.Value().GetMount() != AssetMount::Game) {
            (void)report.path.TryAssign(target.Value().Text());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const AdvancedCopyEntry& earlier : entries) {
            if (earlier.target.Key() == target.Value().Key()) {
                (void)report.path.TryAssign(target.Value().Text());
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        // 자리는 미리 잡았다.
        (void)entries.TryEmplaceBack(rocks::Move(source.Value()), rocks::Move(target.Value()));
    }

    auto scope = BeginWrite();
    if (!scope) {
        return Result<void>::Failure(scope.Error());
    }

    // 2. 원본 id(색인 항목, 없으면 저장하지 않은 새 패키지)·같은 원본 둘·대상 점유(Pump가 반영한
    // 색인으로 본다).
    for (usize at = 0; at < entries.Size(); ++at) {
        AdvancedCopyEntry& entry = entries[at];
        auto indexed = service_->Index().FindByPath(entry.source);
        if (indexed) {
            entry.sourceId = indexed.Value()->id;
        } else if (indexed.Error() == ErrorCode::AlreadyExists) {
            report.diagnostic.code = AssetDiagnosticCode::DuplicatePath;
            (void)report.path.TryAssign(entry.source.Text());
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        } else {
            auto owner = Packages().FindPathOwner(entry.source, AssetId{});
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            if (owner.Value().IsNull()) {
                (void)report.path.TryAssign(entry.source.Text());
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            entry.sourceId = owner.Value();
        }

        for (usize earlier = 0; earlier < at; ++earlier) {
            if (entries[earlier].sourceId == entry.sourceId) {
                (void)report.path.TryAssign(entry.source.Text());
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        auto free = IsPathFree(entry.target);
        if (!free) {
            return Result<void>::Failure(free.Error());
        }

        if (!free.Value()) {
            (void)report.path.TryAssign(entry.target.Text());
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    // 3. 새 id와 바꾸기 표(원본 id → 사본 id, from 오름차순).
    Array<PackageAssetRemap> remap(*allocator_);
    if (auto reserved = remap.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    for (AdvancedCopyEntry& entry : entries) {
        auto made = AssetId::TryNew();
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        entry.copyId = made.Value();
        (void)remap.TryPushBack(PackageAssetRemap{entry.sourceId, entry.copyId});
    }

    remap.Sort([](const PackageAssetRemap& left, const PackageAssetRemap& right) noexcept {
        return GuidLess(left.from.value, right.from.value);
    });

    if (auto reserved = report.copied.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    // 호출 전에 열린 패키지(끝나면 이 호출이 연 원본을 닫는다 — Copy와 같다).
    Array<AssetId> before(*allocator_);
    if (auto reserved = before.TryReserve(Packages().Count()); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < Packages().Count(); ++at) {
        (void)before.TryPushBack(Packages().At(at).id);
    }

    // 4. 한 묶음(기록 하나) 안에서 차례로 복제한다.
    auto group = BeginGroup();
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    Result<void> outcome = Result<void>::Success();
    usize recorded = 0;
    AssetDuplicateResult result(*allocator_);
    AssetOperationReport step(*allocator_);
    for (const AdvancedCopyEntry& entry : entries) {
        const AssetDuplicateRequest request{entry.source.Text(), entry.target.Text(), entry.copyId,
                                            remap.View()};
        outcome = service_->Duplicate(scope.Value().Lock(), request, result, &report.warnings,
                                      &report.diagnostic);
        if (!outcome) {
            report.path.Clear();
            (void)report.path.TryAssign(entry.source.Text());
            break;
        }

        step.Clear();
        step.id = result.id;
        if (auto assigned = step.path.TryAssign(result.path.View()); !assigned) {
            Log::Warning(LogEditorBackend,
                         "The advanced copy of '{Path}' succeeded but could not be recorded for "
                         "undo ({Error})",
                         entry.source.Text(), ErrorCodeName(assigned.Error()));
        } else {
            Record(AssetOperationKind::Duplicate, entry.source.Text(), false, step);
            recorded += step.recorded ? 1 : 0;
        }

        auto copied = report.copied.TryEmplaceBack(*allocator_);
        if (copied) {
            copied.Value()->id = result.id;
            (void)copied.Value()->path.TryAssign(result.path.View());
        }
    }

    // 실패하면 이번에 남긴 단계를 뒤에서부터 되돌린다(없는 id를 가리키는 사본이 남지 않게).
    if (!outcome) {
        AssetOperationReport revert(*allocator_);
        for (; recorded != 0; --recorded) {
            if (auto reverted = RevertGroupStep(revert); !reverted) {
                Log::Error(LogEditorBackend,
                           "{Count} advanced copy result(s) could not be removed after the copy "
                           "failed ({Error}); undo removes them",
                           recorded, ErrorCodeName(reverted.Error()));
                break;
            }
        }

        report.copied.Clear();
    }

    group.Value().End();
    if (auto closed = Packages().CloseOpened(before.View()); !closed) {
        Log::Warning(LogEditorBackend,
                     "The advanced copy sources could not be closed ({Error}); they stay open",
                     ErrorCodeName(closed.Error()));
    }

    if (!outcome) {
        return outcome;
    }

    report.recorded = recorded == entries.Size();
    return Result<void>::Success();
}

} // namespace rocks::editor
