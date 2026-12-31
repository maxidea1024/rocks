#include "AssetDatabaseInternal.h"
#include "AssetImportFailure.h"
#include "AssetImportRun.h"

#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashSet.h>
#include <Core/Hash/TypeHash.h>

// 열린 채 재임포트의 출력 모으기와 마무리다(Docs/Design/MeshEditor 10.10절).
namespace rocks {

namespace {

using asset_database_detail::FailImport;
using asset_database_detail::IsOutputKey;
using asset_database_detail::MadeOutput;

} // namespace

Result<void> AssetService::CommitOpenReimport(ImportRun& run, Span<const AssetId> edited,
                                              Span<const AssetId> propagated,
                                              AssetReimportOpenResult& result,
                                              Array<EditorWarning>* warnings,
                                              AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    const auto fail = [&](ErrorCode error, AssetId asset) noexcept {
        result.propagated.Clear();
        result.states.Clear();
        result.newOutputs.Clear();
        return FailImport<void>(failure, AssetDiagnosticCode::None, error, asset);
    };

    // 주 출력보다 먼저 저장할 것이다(MeshEditor 10.10절 5 — 서비스의 저장 순서와 같다): 앞선
    // 재임포트가 남긴 것, 새 비주 출력, 고친 다른 에셋, 기존 비주 출력, 전파한 에셋.
    Array<AssetId> first(allocator);
    HashSet<AssetId, SeededHash<AssetId>> listed(allocator);
    Result<void> step = Result<void>::Success();
    const auto addFirst = [&](AssetId id) noexcept {
        if (!step || id == run.mainId || listed.Contains(id)) {
            return;
        }

        step = first.TryPushBack(id);
        if (step) {
            if (auto added = listed.Add(id); !added) {
                step = Result<void>::Failure(added.Error());
            }
        }
    };
    const Span<const MadeOutput> outputs = run.context->Outputs();
    for (AssetId id : set_.Find(run.mainId)->saveFirst) {
        addFirst(id);
    }

    for (const MadeOutput& made : outputs) {
        if (made.used && made.created) {
            addFirst(made.id);
        }
    }

    for (AssetId id : edited) {
        addFirst(id);
    }

    for (const MadeOutput& made : outputs) {
        if (made.used && !made.created) {
            addFirst(made.id);
        }
    }

    for (AssetId id : propagated) {
        addFirst(id);
    }

    // 아직 파일이 없는 것을 앞으로 모은다(각각의 차례는 그대로다). 앞선 재임포트가 만들고 저장하지
    // 않은 출력도 여기 든다 — 기존 파일이 디스크에 없는 에셋을 가리킨 채 먼저 바뀌지 않게 한다.
    Array<AssetId> ordered(allocator);
    if (step) {
        step = ordered.TryReserve(first.Size());
    }

    for (usize pass = 0; step && pass < 2; ++pass) {
        for (AssetId id : first) {
            const EditorPackageInfo* info = set_.Find(id);
            const bool unsaved = info != nullptr && info->unsaved;
            if (unsaved == (pass == 0)) {
                (void)ordered.TryPushBack(id);
            }
        }
    }

    // 넣을 상태를 모두 만든다. 여기까지 실패하면 아무것도 바뀌지 않는다.
    struct Applied {
        explicit Applied(Allocator& allocator) noexcept : state(allocator) {
        }

        AssetId id{};
        EditorImportState state;
    };
    Array<Applied> applied(allocator);
    if (step) {
        step = applied.TryReserve(outputs.Size());
    }

    if (step) {
        step = result.states.TryReserve(outputs.Size());
    }

    if (step) {
        step = result.newOutputs.TryReserve(outputs.Size());
    }

    if (step) {
        step = result.propagated.TryAppend(propagated);
    }

    if (step && warnings != nullptr) {
        step = warnings->TryReserve(warnings->Size() + run.pending.Size());
    }

    if (!step) {
        return fail(step.Error(), run.mainId);
    }

    for (const MadeOutput& made : outputs) {
        if (!made.used) {
            continue;
        }

        const bool main = made.key.IsEmpty();
        AssetImportStateChange change(allocator);
        change.id = made.id;
        step = set_.CopyImportState(made.id, change.before);
        if (step && main) {
            step = change.after.record.TryAppend(run.ownedRecord.View());
            if (step) {
                step = change.after.saveFirst.TryAppend(ordered.View());
            }
        } else if (step) {
            ImportRecordInput reference;
            reference.owner = run.mainId;
            auto record = WriteImportRecord(allocator, made.id, reference);
            if (!record) {
                return fail(record.Error(), made.id);
            }

            change.after.record = rocks::Move(record.Value());
            step = change.after.importOwner.TryPushBack(PackageDependencyEntry{
                run.mainId, PackageDependencyKind::ImportOwner, TypeId{}, false});
            if (step) {
                step = change.after.saveFirst.TryAppend(change.before.saveFirst.View());
            }
        }

        Applied one(allocator);
        one.id = made.id;
        if (step) {
            step = one.state.TryAssign(change.after);
        }

        if (!step) {
            return fail(step.Error(), made.id);
        }

        (void)applied.TryPushBack(rocks::Move(one));
        bool isNew = made.created;
        for (const ImportRun::Existing& existing : run.existing) {
            isNew = isNew || (existing.withdrawn && existing.id == made.id);
        }

        if (isNew) {
            (void)result.newOutputs.TryPushBack(made.id);
        }

        if (!made.created) {
            (void)result.states.TryPushBack(rocks::Move(change));
        }
    }

    // 여기부터 실패하지 않는다(모두 열려 있다).
    for (Applied& one : applied) {
        (void)set_.SetImportState(one.id, rocks::Move(one.state));
        // 빠져 있던 출력은 다시 쓰였으므로 보통의 새 패키지다.
        if (set_.Find(one.id)->withdrawn) {
            (void)set_.RestoreUnsaved(one.id);
        } else {
            (void)set_.MarkDirty(one.id);
        }
    }

    for (AssetId id : edited) {
        (void)set_.MarkDirty(id);
    }

    for (AssetId id : propagated) {
        (void)set_.MarkDirty(id);
    }

    if (warnings != nullptr) {
        for (const EditorWarning& warning : run.pending) {
            (void)warnings->TryPushBack(warning);
        }
    }

    run.result->id = run.mainId;
    return Result<void>::Success();
}

Result<void> AssetService::AddOpenOutput(ImportRun& run, StringView key, AssetId id, TypeId type,
                                         Array<EditorWarning>* warnings,
                                         AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    if (run.existing.Size() >= MaxImporterOutputs) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::CapacityExceeded,
                                id);
    }

    auto opened = set_.Open(id, warnings, failure);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (auto allowed = run.AllowLostReferences(id); !allowed) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, allowed.Error(), id);
    }

    // 이미 있는 출력은 임포터를 부르기 전에 모두 본다(하나라도 저장할 수 없으면 쓰지 않는다).
    if (auto writable = set_.CheckWritable(id, failure, run.lostReferences.View()); !writable) {
        return writable;
    }

    const EditorPackageInfo& info = *set_.Find(id);
    if (id != run.mainId &&
        (info.importOwner.IsEmpty() || info.importOwner[0].asset != run.mainId)) {
        auto refused =
            FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument, id);
        if (failure != nullptr) {
            failure->related = run.mainId;
        }

        return refused;
    }

    // 대표 에셋(이름 빈 자식)은 패키지에 늘 있다. 그 타입이 기록과 같아야 한다.
    const ObjectHandle asset = set_.Registry().FindChild(set_.Access(), opened.Value(), "").Value();
    auto lease = set_.Registry().AcquireType(set_.Access(), asset);
    if (!lease) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, lease.Error(), id);
    }

    if (type != TypeId{} && lease.Value().Id() != type) {
        return FailImport<void>(failure, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch,
                                id);
    }

    ImportRun::Existing existing(allocator);
    existing.id = id;
    existing.type = lease.Value().Id();
    existing.asset = asset;
    existing.withdrawn = info.withdrawn;
    Result<void> step = existing.key.TryAssign(key);
    if (step && info.unsaved) {
        step = existing.path.TryAssign(info.logicalPath.View());
    } else if (auto found = index_.FindById(id); step && found) {
        step = existing.path.TryAssign(found.Value()->path.View());
    } else if (step && set_.Find(id)->missing) {
        // 파일이 사라졌다고 표시한 패키지는 색인에 없다 — 기본 경로로 알린다(결과 표시용).
        step = existing.path.TryAssign(run.member->path);
        if (step && !key.IsEmpty()) {
            step = existing.path.TryAppend("_");
        }

        if (step) {
            step = existing.path.TryAppend(key);
        }
    } else if (step) {
        step = Result<void>::Failure(found.Error());
    }

    if (step) {
        step = run.existing.TryPushBack(rocks::Move(existing));
    }

    return step ? Result<void>::Success()
                : FailImport<void>(failure, AssetDiagnosticCode::None, step.Error(), id);
}

Result<void> AssetService::CollectOpenOutputs(ImportRun& run, const AssetIndexEntry& main,
                                              Array<EditorWarning>* warnings,
                                              AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    // 기록 출력: 열린 패키지 → 색인 차례다. 둘 다 없으면(지웠거나 저장하지 않고 닫음) 그 key는 새
    // 출력이다.
    for (const ImportOutput& output : run.recorded.outputs) {
        if (set_.Find(output.asset) == nullptr) {
            auto found = index_.FindById(output.asset);
            if (!found && found.Error() == ErrorCode::NotFound) {
                continue;
            }

            if (!found) {
                return FailImport<void>(failure, AssetDiagnosticCode::DuplicateAssetId,
                                        found.Error(), output.asset);
            }
        }

        if (auto added = AddOpenOutput(run, output.outputKey.View(), output.asset, output.type,
                                       warnings, failure);
            !added) {
            return added;
        }
    }

    // 고아 입양: 이 주 출력이 owner이고 경로가 `<주 경로>_<key>`인데 기록에 없는 것이다. 색인의
    // 후보(앞선 실패가 남긴 것)와, 저장하지 않은 열린 패키지(실행 취소로 기록에서 빠진 것)를 본다.
    const StringView mainPath = main.path.View();
    const auto outputKey = [mainPath](StringView path) noexcept {
        const usize prefix = mainPath.ByteCount();
        if (path.ByteCount() <= prefix + 1 ||
            !path.StartsWith(mainPath, StringComparison::CaseSensitive) ||
            path.Data()[prefix] != '_') {
            return StringView();
        }

        const StringView key = path.SliceBytes(prefix + 1, path.ByteCount() - prefix - 1);
        return IsOutputKey(key) ? key : StringView();
    };
    struct Candidate {
        explicit Candidate(Allocator& allocator) noexcept : key(allocator) {
        }

        AssetId id{};
        String key;
    };
    Array<Candidate> candidates(allocator);
    Result<void> step = Result<void>::Success();
    const auto consider = [&](AssetId id, StringView path) noexcept {
        const StringView key = outputKey(path);
        bool listed = !step || key.IsEmpty() || id == run.mainId;
        for (const ImportRun::Existing& existing : run.existing) {
            listed = listed || existing.id == id || existing.key.View() == key;
        }

        for (const Candidate& candidate : candidates) {
            listed = listed || candidate.id == id || candidate.key.View() == key;
        }

        if (listed) {
            return;
        }

        Candidate candidate(allocator);
        candidate.id = id;
        step = candidate.key.TryAssign(key);
        if (step) {
            step = candidates.TryPushBack(rocks::Move(candidate));
        }
    };
    Array<const AssetIndexEntry*> referencing(allocator);
    step = index_.FindByOwner(run.mainId, referencing);
    for (const AssetIndexEntry* entry : referencing) {
        if (!entry->duplicateId) {
            consider(entry->id, entry->path.View());
        }
    }

    for (usize index = 0; index < set_.Count(); ++index) {
        const EditorPackageInfo& info = set_.At(index);
        if (info.unsaved && !info.importOwner.IsEmpty() &&
            info.importOwner[0].asset == run.mainId) {
            consider(info.id, info.logicalPath.View());
        }
    }

    if (!step) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, step.Error(), run.mainId);
    }

    for (const Candidate& candidate : candidates) {
        if (auto added =
                AddOpenOutput(run, candidate.key.View(), candidate.id, TypeId{}, warnings, failure);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
