#include "AssetDatabaseInternal.h"
#include "AssetImportFailure.h"
#include "AssetImportRun.h"
#include "EditorPackageReferences.h"

#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Algorithms.h>
#include <Core/FileError.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Progress/ProgressScope.h>
#include <ReflectionText/TextAssignments.h>

// 새 임포트·재임포트·묶음 임포트다(Docs/Design/AssetSystem 7.1절 18 A2f1b·A2f2a, 7.1절 19 A2f3d).
// 진입 함수와 묶음 본문을 둔다. 판정은
// AssetServiceImportPrepare.cpp·AssetServiceImportReimport.cpp, 원본 미리 보기는
// AssetServiceImportInspect.cpp, 임포터 실행은 AssetServiceImportStage.cpp, 열린 채 재임포트는
// AssetServiceImportOpen.cpp다.
namespace rocks {

namespace {

using asset_database_detail::EditedAsset;
using asset_database_detail::FailImport;
using asset_database_detail::FailTakenId;
using asset_database_detail::ImportGroupMember;
using asset_database_detail::MadeCompanion;
using asset_database_detail::MadeOutput;
using asset_database_detail::OpenWriteGate;
using reflection_text::TextAssignment;
using reflection_text::TextDiagnostics;

} // namespace

Result<void> AssetService::Import(const AssetDatabaseLock& lock, StringView path,
                                  Span<const AssetImportSourceInput> sources, StringView importer,
                                  Span<const TextAssignment> assignments,
                                  TextDiagnostics& diagnostics, AssetImportResult& result,
                                  Array<EditorWarning>* warnings, AssetDiagnostic* failure,
                                  const AssetImportIds& ids,
                                  Span<const StringView> reservedKeys) noexcept {
    AssetImportGroupMember member;
    member.path = path;
    member.sources = sources;
    member.importer = importer;
    member.assignments = assignments;
    member.ids = ids;
    member.reservedKeys = reservedKeys;
    return RunImportGroup(lock, Span<const AssetImportGroupMember>(&member, 1), diagnostics,
                          Span<AssetImportResult>(&result, 1), warnings, failure, false);
}

Result<void> AssetService::Reimport(const AssetDatabaseLock& lock, StringView path,
                                    Span<const AssetImportSourceInput> overrides,
                                    Span<const TextAssignment> assignments,
                                    TextDiagnostics& diagnostics, AssetImportResult& result,
                                    Array<EditorWarning>* warnings, AssetDiagnostic* failure,
                                    bool replaceSources) noexcept {
    AssetImportGroupMember member;
    member.path = path;
    member.sources = overrides;
    member.assignments = assignments;
    member.reimport = true;
    member.replaceSources = replaceSources;
    return RunImportGroup(lock, Span<const AssetImportGroupMember>(&member, 1), diagnostics,
                          Span<AssetImportResult>(&result, 1), warnings, failure, false);
}

Result<void> AssetService::ReimportOpen(
    const AssetDatabaseLock& lock, StringView path, Span<const AssetImportSourceInput> overrides,
    Span<const TextAssignment> assignments, AssetReimportObserver& observer,
    TextDiagnostics& diagnostics, AssetReimportOpenResult& result, Array<EditorWarning>* warnings,
    AssetDiagnostic* failure, bool replaceSources, StringView importer) noexcept {
    result.propagated.Clear();
    result.states.Clear();
    result.newOutputs.Clear();
    AssetImportGroupMember member;
    member.path = path;
    member.sources = overrides;
    member.importer = importer;
    member.assignments = assignments;
    member.reimport = true;
    member.replaceSources = replaceSources;
    const OpenReimport open{observer, result};
    return RunImportGroup(lock, Span<const AssetImportGroupMember>(&member, 1), diagnostics,
                          Span<AssetImportResult>(&result.imported, 1), warnings, failure, false,
                          &open);
}

Result<void>
AssetService::ImportGroup(const AssetDatabaseLock& lock, Span<const AssetImportGroupMember> members,
                          TextDiagnostics& diagnostics, Span<AssetImportResult> results,
                          Array<EditorWarning>* warnings, AssetDiagnostic* failure) noexcept {
    return RunImportGroup(lock, members, diagnostics, results, warnings, failure, true);
}

Result<void> AssetService::RunImportGroup(const AssetDatabaseLock& lock,
                                          Span<const AssetImportGroupMember> members,
                                          TextDiagnostics& diagnostics,
                                          Span<AssetImportResult> results,
                                          Array<EditorWarning>* warnings, AssetDiagnostic* failure,
                                          bool group, const OpenReimport* open) noexcept {
    Allocator& allocator = *allocator_;
    auto clearResults = [&]() noexcept {
        for (AssetImportResult& result : results) {
            result.id = AssetId{};
            result.path.Clear();
            result.outputs.Clear();
            result.edited.Clear();
            result.companions.Clear();
        }
    };
    clearResults();
    if (!initialized_ || !lock.IsHeldFor(*layout_) || members.IsEmpty() ||
        members.Size() > MaxImportGroupMembers || results.Size() != members.Size()) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 실패한 구성원 번호다. 묶음(공개 ImportGroup)의 실패 진단은 detail = 그 번호, asset이 비면 그
    // 구성원의 주 출력이다(단일 Import·Reimport는 진단을 그대로 둔다 — detail은 원본 번호 등).
    usize current = 0;
    Array<UniquePtr<ImportRun>> runs(allocator);
    auto mark = [&](ErrorCode error) noexcept {
        if (group && failure != nullptr) {
            failure->detail = current;
            if (failure->asset.IsNull() && current < runs.Size()) {
                failure->asset = runs[current]->mainId;
            }
        }

        return Result<void>::Failure(error);
    };
    if (auto reserved = runs.TryReserve(members.Size()); !reserved) {
        return mark(FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error()).Error());
    }

    // 지금 열린 id(id 순)다: 실패하면 이번에 연 것만 닫고, 재임포트의 Busy 판정도 이것으로 한다
    // (앞 구성원이 의존으로 연 다른 구성원은 Busy가 아니다 — Hard 순환).
    Array<AssetId> before(allocator);
    if (auto reserved = before.TryReserve(set_.Count()); !reserved) {
        return mark(FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error()).Error());
    }

    for (usize index = 0; index < set_.Count(); ++index) {
        (void)before.TryPushBack(set_.At(index).id);
    }

    // 고친 다른 에셋(7.1절 20 A2f4 — 묶음 전체에서 id마다 한 번, 구성원 순서·부른 순서)과 그 가운데
    // 저장을 마친 수(앞에서부터)다.
    Array<AssetId> edited(allocator);
    usize editedSaved = 0;
    // EditAsset으로 고친, 전부터 열려 있던 대상은 실패하면 메모리 값이 디스크와 다르므로 dirty로
    // 둔다(이번 실행이 연 대상은 DiscardOpened가 버린다). 이미 저장한 대상은 디스크와 같으므로 두지
    // 않는다.
    auto markEditedDirty = [&]() noexcept {
        for (const UniquePtr<ImportRun>& run : runs) {
            if (run->context.Get() == nullptr) {
                continue;
            }

            for (const EditedAsset& one : run->context->Edited()) {
                bool saved = false;
                for (usize at = 0; at < editedSaved; ++at) {
                    saved = saved || edited[at] == one.id;
                }

                if (one.wasOpen && !saved) {
                    (void)set_.MarkDirty(one.id);
                }
            }
        }
    };
    // 일 전부터 열려 있던 전파 대상이다(실패하면 메모리 값이 디스크와 달라지므로 dirty로 둔다).
    Array<AssetId> propagatedOpen(allocator);
    auto markOpenDirty = [&]() noexcept {
        for (AssetId id : propagatedOpen) {
            (void)set_.MarkDirty(id);
        }
    };
    // 이번 실행이 연 패키지를 닫는다. 이 호출 안에서만 열려 있었으므로 닫기 guard에 묻지 않는다 —
    // guard는 닫힐 때 에디터의 모든 실행 취소 기록을 지운다. 전부터 열려 있던 에셋을 고쳤으면 그
    // 기록은 더 맞지 않으므로 따로 알린다.
    auto closeOpened = [&]() noexcept {
        (void)set_.DiscardOpened(before.View());
        EditorPackageCloseGuard* guard = set_.CloseGuard();
        if (guard == nullptr) {
            return;
        }

        for (const UniquePtr<ImportRun>& run : runs) {
            if (run->context.Get() == nullptr) {
                continue;
            }

            for (const EditedAsset& one : run->context->Edited()) {
                if (one.wasOpen) {
                    guard->OnContentReplaced(one.id);
                }
            }
        }

        for (AssetId id : propagatedOpen) {
            guard->OnContentReplaced(id);
        }
    };
    auto abandon = [&](const Result<void>& failed) noexcept {
        // 열린 채 재임포트는 부르는 쪽이 값을 되돌린 뒤 닫는다(MeshEditor 10.10절 6).
        if (open != nullptr) {
            for (const UniquePtr<ImportRun>& run : runs) {
                if (run->context.Get() != nullptr) {
                    run->context->DropAddedBulks();
                }
            }

            clearResults();
            return mark(failed.Error());
        }

        markOpenDirty();
        markEditedDirty();
        closeOpened();
        clearResults();
        return mark(failed.Error());
    };

    Optional<OpenWriteGate> gate;
    if (open != nullptr) {
        gate.Emplace(allocator, set_, open->observer);
    }

    // 판정(하나라도 실패하면 아무것도 쓰지 않는다).
    for (current = 0; current < members.Size(); ++current) {
        auto made = UniquePtr<ImportRun>::TryMake(allocator, allocator, *layout_);
        if (!made) {
            return abandon(FailImport<void>(failure, AssetDiagnosticCode::None, made.Error()));
        }

        ImportRun& run = *made.Value();
        run.member = &members[current];
        run.result = &results[current];
        run.gate = open != nullptr ? &*gate : nullptr;
        (void)runs.TryPushBack(rocks::Move(made.Value()));
        // 재임포트는 id를 이미 지킨다(7.1절 22 A2g).
        const AssetImportIds& ids = members[current].ids;
        if (members[current].reimport && (!ids.main.IsNull() || !ids.outputs.IsEmpty())) {
            return abandon(FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                            ErrorCode::InvalidArgument));
        }

        auto prepared =
            members[current].reimport
                ? PrepareReimport(run, before.View(), open != nullptr, warnings, failure)
                : PrepareImport(run, failure);
        if (!prepared) {
            return abandon(prepared);
        }
    }

    // 같은 경로 둘(경로 키 — 새 구성원끼리는 색인이 못 본다).
    for (current = 1; current < runs.Size(); ++current) {
        for (usize other = 0; other < current; ++other) {
            if (runs[other]->path->Key() == runs[current]->path->Key()) {
                return abandon(FailImport<void>(failure, AssetDiagnosticCode::None,
                                                ErrorCode::InvalidArgument, runs[current]->mainId));
            }
        }
    }

    // 구성원 사이 id(7.1절 22 A2g): 주 id와 지정 출력 id가 다른 구성원의 것과 겹치지 않는다(한
    // 구성원 안은 PrepareImport가 봤다 — 새 id끼리는 사실상 겹치지 않지만 같은 규칙으로 본다).
    const auto sharesId = [](const ImportRun& left, const ImportRun& right,
                             AssetId& shared) noexcept {
        const auto has = [](const ImportRun& run, AssetId id) noexcept {
            bool found = run.mainId == id;
            for (const AssetImportOutputId& requested : run.member->ids.outputs) {
                found = found || requested.id == id;
            }

            return found;
        };
        shared = left.mainId;
        if (has(right, shared)) {
            return true;
        }

        for (const AssetImportOutputId& requested : left.member->ids.outputs) {
            shared = requested.id;
            if (has(right, shared)) {
                return true;
            }
        }

        return false;
    };
    for (current = 1; current < runs.Size(); ++current) {
        for (usize other = 0; other < current; ++other) {
            AssetId shared{};
            if (sharesId(*runs[current], *runs[other], shared)) {
                return abandon(FailTakenId<void>(failure, shared, runs[current]->mainId));
            }
        }
    }

    // 새 구성원의 주 출력을 먼저 만든다(임포터가 MemberAsset·OpenAsset으로 다른 구성원을 Hard로
    // 건다 — 그 뒤 다른 구성원의 추가 출력이 이 경로를 청하면 DuplicatePath다).
    Array<ImportGroupMember> table(allocator);
    if (auto reserved = table.TryReserve(runs.Size()); !reserved) {
        current = 0;
        return abandon(FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error()));
    }

    for (current = 0; current < runs.Size(); ++current) {
        ImportRun& run = *runs[current];
        if (!run.member->reimport) {
            const AssetImporterInfo& info = run.importer->Info();
            auto lease = types_->Acquire(info.outputType);
            if (!lease || !lease.Value().IsA(GeneratedType<Asset>::Id()) ||
                HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract)) {
                return abandon(FailImport<void>(failure, AssetDiagnosticCode::TypeMismatch,
                                                !lease && lease.Error() != ErrorCode::TypeMismatch
                                                    ? lease.Error()
                                                    : ErrorCode::InvalidArgument,
                                                run.mainId));
            }

            ImportRun::Existing main(allocator);
            Result<void> step = main.path.TryAssign(run.path->Text());
            if (step) {
                step = run.existing.TryReserve(run.existing.Size() + 1);
            }

            if (!step) {
                return abandon(
                    FailImport<void>(failure, AssetDiagnosticCode::None, step.Error(), run.mainId));
            }

            AssetDiagnostic diagnostic;
            auto created = set_.Create(*run.path, info.outputType, run.mainId, &diagnostic);
            if (!created) {
                if (failure != nullptr) {
                    *failure = diagnostic;
                }

                return abandon(Result<void>::Failure(created.Error()));
            }

            // Create는 패키지를 준다 — 대표 에셋(이름 빈 자식)은 방금 만든 패키지에 있다.
            main.id = run.mainId;
            main.type = info.outputType;
            main.asset = set_.Registry().FindChild(set_.Access(), created.Value(), "").Value();
            main.created = true;
            (void)run.existing.TryPushBack(rocks::Move(main));
        }

        ObjectHandle asset{};
        for (const ImportRun::Existing& existing : run.existing) {
            asset = existing.key.IsEmpty() ? existing.asset : asset;
        }

        (void)table.TryPushBack(ImportGroupMember{run.mainId, asset});
    }

    // 구성원 출력 id(주 출력·재임포트 기록 출력)다 — EditAsset이 거부한다(7.1절 20 A2f4).
    Array<AssetId> groupOwned(allocator);
    for (current = 0; current < runs.Size(); ++current) {
        for (const ImportRun::Existing& existing : runs[current]->existing) {
            if (auto pushed = groupOwned.TryPushBack(existing.id); !pushed) {
                return abandon(
                    FailImport<void>(failure, AssetDiagnosticCode::None, pushed.Error()));
            }
        }
    }

    // 구성원 순서대로 임포터를 부른다(구성원마다 자기 문맥과 진행 구간 하나).
    ProgressScope progress(static_cast<double>(runs.Size()));
    for (current = 0; current < runs.Size(); ++current) {
        progress.EnterStep();
        if (auto staged = StageImport(*runs[current], table.View(), current, before.View(),
                                      groupOwned.View(), diagnostics, warnings, failure);
            !staged) {
            return abandon(staged);
        }
    }

    // 원소 재임포트 전파(Docs/Design/AssetSystem 12.14절 A5j2 — UE UReimportTextureFactory):
    // 재임포트한 주 출력을 EditorOnly로 참조하는 에셋을 열어 원본 재구성 hook을 Propagate로 부른다.
    // hook이 원본을 실제로 다시 쓴 에셋만 정규화하고 원소 뒤에 저장한다(묶음과 무관한 참조자 —
    // compositeTexture 등 — 는 바꾸지도 저장하지도 않는다). 저장 전에 하므로 hook 실패·저장할 수
    // 없는 대상(읽기 전용· 미해결 import)·저장하지 않은 편집이 있는 열린 대상(Busy)이면 아무것도
    // 저장하지 않는다.
    Array<AssetId> propagated(allocator);
    for (current = 0; current < runs.Size(); ++current) {
        ImportRun& run = *runs[current];
        if (!run.member->reimport) {
            continue;
        }

        ObjectHandle changed{};
        for (const ImportRun::Existing& existing : run.existing) {
            changed = existing.key.IsEmpty() ? existing.asset : changed;
        }

        Array<const AssetIndexEntry*> referencers(allocator);
        if (auto listed = index_.Referencers(
                run.mainId, DependencyKindBit(PackageDependencyKind::EditorOnly), referencers);
            !listed) {
            return abandon(FailImport<void>(failure, AssetDiagnosticCode::None, listed.Error()));
        }

        Array<AssetId> targets(allocator);
        Result<void> gathered = targets.TryReserve(referencers.Size());
        for (const AssetIndexEntry* referencer : referencers) {
            if (gathered) {
                gathered = targets.TryPushBack(referencer->id);
            }
        }

        // 열린 채 재임포트는 저장하지 않은 참조도 따른다(색인에는 없다). 이번에 만든 출력은
        // 임포터가 방금 채웠다.
        if (gathered && open != nullptr) {
            Array<AssetId> live(allocator);
            gathered = set_.Referencers(run.mainId, live);
            for (AssetId id : live) {
                bool known = false;
                for (AssetId one : targets) {
                    known = known || one == id;
                }

                for (const MadeOutput& made : run.context->Outputs()) {
                    known = known || (made.created && made.id == id);
                }

                if (gathered && !known) {
                    gathered = targets.TryPushBack(id);
                }
            }
        }

        if (!gathered) {
            return abandon(FailImport<void>(failure, AssetDiagnosticCode::None, gathered.Error()));
        }

        for (const AssetId referencer : targets) {
            bool member = false;
            for (const UniquePtr<ImportRun>& other : runs) {
                member = member || other->mainId == referencer;
            }

            bool seen = false;
            for (AssetId id : propagated) {
                seen = seen || id == referencer;
            }

            if (member || seen) {
                continue;
            }

            // 일 전부터 열려 있고 저장하지 않은 편집이 있으면 그 편집까지 저장하게 되므로 Busy다
            // (재임포트 구성원의 Busy 규칙과 같다).
            const usize at =
                algo::LowerBound(before.View(), referencer, [](AssetId left, AssetId key) noexcept {
                    return GuidLess(left.value, key.value);
                });
            const bool wasOpen = at < before.Size() && before[at] == referencer;
            const EditorPackageInfo* openInfo = set_.Find(referencer);
            if (open == nullptr && wasOpen && openInfo != nullptr && openInfo->dirty) {
                return abandon(FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::Busy,
                                                referencer));
            }

            AssetDiagnostic diagnostic;
            auto opened = set_.Open(referencer, warnings, &diagnostic);
            if (!opened) {
                if (failure != nullptr) {
                    *failure = diagnostic;
                }

                return abandon(Result<void>::Failure(opened.Error()));
            }

            auto representative = set_.Registry().FindChild(set_.Access(), opened.Value(), "");
            Result<void> step = representative ? Result<void>::Success()
                                               : Result<void>::Failure(representative.Error());
            bool rebuilt = false;
            if (step) {
                step = set_.RebuildSource(representative.Value(), referencer, {},
                                          AssetSourceRebuildCause::Propagate, changed, warnings,
                                          &diagnostic, &rebuilt, run.gate);
                // 쓰기 문이 거부했으면(hook은 진단을 남기지 않는다) 그 진단이다.
                if (!step && run.gate != nullptr && diagnostic.code == AssetDiagnosticCode::None &&
                    run.gate->LastFailure().asset == referencer &&
                    run.gate->LastFailure().error == step.Error()) {
                    diagnostic = run.gate->LastFailure();
                } else if (step && run.gate != nullptr && run.gate->Refusal() != nullptr) {
                    diagnostic = *run.gate->Refusal();
                    step = Result<void>::Failure(diagnostic.error);
                }
            }

            if (step && rebuilt) {
                if (wasOpen) {
                    step = propagatedOpen.TryPushBack(referencer);
                }

                // 저장할 수 없는 대상은 지금 거부한다(Save와 같은 진단 — 원소를 저장하기 전에).
                const EditorPackageInfo* info = set_.Find(referencer);
                if (step && info != nullptr && info->readOnly) {
                    diagnostic = AssetDiagnostic{};
                    diagnostic.code = AssetDiagnosticCode::NewerVersion;
                    diagnostic.error = ErrorCode::Unsupported;
                    diagnostic.asset = referencer;
                    step = Result<void>::Failure(ErrorCode::Unsupported);
                } else if (step && info != nullptr && info->writeProtected) {
                    diagnostic = AssetDiagnostic{};
                    diagnostic.error = ErrorCode::PermissionDenied;
                    diagnostic.asset = referencer;
                    step = Result<void>::Failure(ErrorCode::PermissionDenied);
                } else if (step && info != nullptr) {
                    step = editor_package_detail::CheckReferences(
                        allocator, set_.Registry(), set_.Access(), *info, {}, diagnostic);
                }

                if (step) {
                    step = set_.NormalizeSettings(representative.Value(), referencer, {});
                }

                if (step) {
                    step = propagated.TryPushBack(referencer);
                }
            }

            if (!step) {
                if (failure != nullptr) {
                    *failure = diagnostic.code != AssetDiagnosticCode::None ? diagnostic
                                                                            : AssetDiagnostic{};
                    if (diagnostic.code == AssetDiagnosticCode::None) {
                        failure->error = step.Error();
                        failure->asset = referencer;
                    }
                }

                return abandon(Result<void>::Failure(step.Error()));
            }
        }
    }

    // 고친 다른 에셋을 모은다(묶음 전체 수도 MaxImportEditedAssets 이하 — 구성원마다 문맥이 보고,
    // 여기서 합을 본다).
    for (current = 0; current < runs.Size(); ++current) {
        for (const EditedAsset& one : runs[current]->context->Edited()) {
            bool seen = false;
            for (AssetId id : edited) {
                seen = seen || id == one.id;
            }

            if (seen) {
                continue;
            }

            if (edited.Size() >= MaxImportEditedAssets) {
                return abandon(FailImport<void>(failure, AssetDiagnosticCode::None,
                                                ErrorCode::CapacityExceeded, one.id));
            }

            if (auto pushed = edited.TryPushBack(one.id); !pushed) {
                return abandon(
                    FailImport<void>(failure, AssetDiagnosticCode::None, pushed.Error()));
            }
        }
    }

    // 열린 채 재임포트는 저장하지 않는다 — 임포트 상태를 넣고 dirty로 둔다.
    if (open != nullptr) {
        current = 0;
        if (auto committed = CommitOpenReimport(*runs[0], edited.View(), propagated.View(),
                                                open->result, warnings, failure);
            !committed) {
            return abandon(committed);
        }

        return Result<void>::Success();
    }

    // 끊긴 참조가 남아 저장할 수 없는 기존 파일이 있으면 하나도 저장하지 않는다. 저장이 막을 때는
    // 다른 파일을 이미 바꾼 뒤일 수 있다. 전파한 에셋은 위에서 보았다.
    Array<EditorApprovedDrop> gone(allocator);
    for (current = 0; current < runs.Size(); ++current) {
        if (auto collected = runs[current]->CollectGoneReferences(gone); !collected) {
            return abandon(FailImport<void>(failure, AssetDiagnosticCode::None, collected.Error()));
        }
    }

    const auto checkReferences = [&](AssetId id) noexcept -> Result<void> {
        AssetDiagnostic diagnostic;
        auto checked = editor_package_detail::CheckReferences(
            allocator, set_.Registry(), set_.Access(), *set_.Find(id), gone.View(), diagnostic);
        if (!checked && failure != nullptr) {
            *failure = diagnostic;
        }

        return checked;
    };
    for (current = 0; current < runs.Size(); ++current) {
        for (const MadeOutput& made : runs[current]->context->Outputs()) {
            if (!made.used || made.created) {
                continue;
            }

            if (auto resolved = checkReferences(made.id); !resolved) {
                return abandon(resolved);
            }
        }
    }

    current = 0;
    for (const AssetId id : edited) {
        if (auto resolved = checkReferences(id); !resolved) {
            return abandon(resolved);
        }
    }

    // 저장 준비(저장 사이에 할당이 실패하지 않게): 되돌리기의 OS 경로 버퍼·새 파일 이름 표·색인
    // 갱신 이름 표.
    current = 0;
    usize outputCount = 0;
    usize pendingCount = 0;
    for (const UniquePtr<ImportRun>& run : runs) {
        outputCount += run->context->Outputs().Size() + run->context->Companions().Size();
        pendingCount += run->pending.Size();
    }

    Array<String> savedFiles(allocator);
    // savedFiles의 마운트다(4.7절 — 출력 경로마다 다를 수 있다).
    Array<AssetMount> savedMounts(allocator);
    Array<AssetId> savedIds(allocator);
    Array<StringView> savedNames(allocator);
    String target(allocator);
    Result<void> step = savedFiles.TryReserve(outputCount);
    if (step) {
        step = savedIds.TryReserve(outputCount);
    }

    if (step) {
        step = savedMounts.TryReserve(outputCount);
    }

    if (step) {
        step = savedNames.TryReserve(outputCount);
    }

    if (step) {
        step = target.TryReserve(MaxNativePathBytes() + 1);
    }

    if (!step) {
        return abandon(FailImport<void>(failure, AssetDiagnosticCode::None, step.Error()));
    }

    // `/Engine` 구성원이 있으면 출력 저장·되돌리기 전체를 한 엔진 쓰기 구간에서 한다(출력 사이에
    // 다른 프로세스가 끼지 않게 — 4.7절 5 "EC1b 구현 세부" 1).
    EditorEngineWrite engineWrite(set_);
    for (const UniquePtr<ImportRun>& one : runs) {
        if (auto begun = engineWrite.Begin(layout_->MountOf(*one->path)); !begun) {
            return abandon(FailImport<void>(failure, AssetDiagnosticCode::None, begun.Error()));
        }
    }

    // 기존 파일(재임포트의 기존 출력·주 출력)을 하나라도 교체했는지다. 교체한 기존 파일은 새 파일을
    // Hard로 가리킬 수 있으므로 그 뒤의 실패는 새 파일을 지우지 않는다(디스크에는 참조가 닫힌
    // 상태만 남는다 — 교차 검증 필수 2, 남은 새 출력은 다시 실행하면 고아 입양으로 수렴한다).
    bool existingSaved = false;
    // 저장 실패의 되돌리기: 연 패키지를 닫고, 기존 파일을 교체하기 전이면 이번에 쓴 새 파일을
    // 지운다(못 지우면 경고 OrphanNotDeleted).
    auto rollback = [&](const AssetDiagnostic& diagnostic) noexcept {
        markOpenDirty();
        markEditedDirty();
        closeOpened();
        for (usize index = 0; index < savedFiles.Size() && !existingSaved; ++index) {
            target.Clear();
            (void)target.TryAppend(layout_->ContentDirectory(savedMounts[index]));
            (void)target.TryAppend("/");
            (void)target.TryAppend(savedFiles[index].View());
            // 경고 자리는 저장마다 미리 잡았다(실패하지 않는다).
            if (const platform::FileStatus deleted =
                    files_->Delete(target.View().Data(), target.View().ByteCount());
                !deleted && warnings != nullptr) {
                EditorWarning warning;
                warning.kind = EditorWarningKind::OrphanNotDeleted;
                warning.diagnostic.error = FileErrorCode(deleted);
                warning.diagnostic.asset = savedIds[index];
                (void)warnings->TryPushBack(warning);
            }

            (void)savedNames.TryPushBack(savedFiles[index].View());
        }

        // 색인에서 지운 파일을 뺀다. 갱신이 실패하면(할당·읽기) 이 서비스의 색인은 다음
        // 갱신·검색까지 지운 파일 항목을 남긴다(같은 경로 임포트는 DuplicatePath — 7.1절 18).
        // 마운트마다 따로 갱신한다(색인 갱신은 마운트 하나씩 — 4.7절 4). 이름은 savedFiles와 같은
        // 순서다.
        for (usize mountIndex = 0; mountIndex < layout_->MountCount(); ++mountIndex) {
            const AssetMount mount = AssetMountAt(mountIndex);
            usize kept = 0;
            for (usize index = 0; index < savedNames.Size(); ++index) {
                if (savedMounts[index] == mount) {
                    savedNames[kept++] = savedNames[index];
                }
            }

            if (kept != 0) {
                AssetIndexRefreshPaths paths;
                paths.files = Span<const StringView>(savedNames.Data(), kept);
                paths.mount = mount;
                (void)index_.RefreshPaths(*files_, paths, read_);
            }

            // 다음 마운트를 위해 이름을 다시 채운다(순서는 savedFiles와 같다).
            for (usize index = 0; index < savedNames.Size(); ++index) {
                savedNames[index] = savedFiles[index].View();
            }
        }

        // 기존 파일을 교체한 뒤의 실패는 주 출력까지 저장한 구성원의 결과(id·경로·출력)를
        // 남긴다 — 새 구성원이었으면 그 파일이 남으므로 호출자는 다음 실행에서 그 구성원을
        // 재임포트로 넘긴다(그래야 수렴한다 — 새 임포트면 DuplicatePath). 나머지는 비운다.
        for (const UniquePtr<ImportRun>& run : runs) {
            AssetImportResult& result = *run->result;
            if (existingSaved && run->mainSaved) {
                result.id = run->mainId;
                // 저장한 고친 에셋만 남긴다(할당하지 않는다).
                for (usize at = result.edited.Size(); at > 0; --at) {
                    bool saved = false;
                    for (usize done = 0; done < editedSaved; ++done) {
                        saved = saved || edited[done] == result.edited[at - 1].id;
                    }

                    if (!saved) {
                        (void)result.edited.TryRemoveAt(at - 1);
                    }
                }

                continue;
            }

            result.id = AssetId{};
            result.path.Clear();
            result.outputs.Clear();
            result.edited.Clear();
            result.companions.Clear();
        }

        if (failure != nullptr) {
            *failure = diagnostic;
        }

        return mark(diagnostic.error);
    };
    // id를 저장하기 직전마다 저장 경고(NotDurable·고아 임시 파일·null로 저장한 끊긴 참조)와
    // 되돌리기 경고(새 파일마다 하나)·구성원 경고 자리를 잡는다.
    constexpr usize SaveWarnings = 2;
    auto reserveWarnings = [&](AssetId id) noexcept {
        return warnings == nullptr ? Result<void>::Success()
                                   : warnings->TryReserve(warnings->Size() + SaveWarnings +
                                                          set_.Find(id)->openUnresolved.Size() +
                                                          savedFiles.Capacity() + pendingCount);
    };
    EditorSaveOptions save;
    save.approvedDrops = gone.View();
    // 패키지 하나에 기록(record — owner는 ImportOwner 의존, 주 출력은 null)을 두고 저장한다.
    auto saveOne = [&](AssetId id, Span<const uint8> record, AssetId owner,
                       bool created) noexcept -> Result<void> {
        AssetDiagnostic diagnostic;
        Result<void> saved = set_.SetImportRecord(id, record, owner);
        // 저장 뒤 파일 이름을 담을 자리를 먼저 잡는다(저장 뒤 복사가 실패하면 그 파일을 되돌리기
        // 목록에 넣지 못해 고아로 남는다). 기존 파일은 실패해도 지우지 않으므로 이름을 담지 않는다.
        String file(allocator);
        if (saved && created) {
            saved = file.TryReserve(MaxNativePathBytes());
        }

        if (saved) {
            saved = reserveWarnings(id);
        }

        if (!saved) {
            diagnostic = AssetDiagnostic{};
            diagnostic.error = saved.Error();
            diagnostic.asset = id;
            return rollback(diagnostic);
        }

        if (saved = set_.Save(id, lock, save, warnings, &diagnostic); !saved) {
            return rollback(diagnostic);
        }

        if (created) {
            (void)file.TryAssign(set_.Find(id)->fileName.View());
            (void)savedMounts.TryPushBack(set_.Find(id)->mount);
            (void)savedFiles.TryPushBack(rocks::Move(file));
            (void)savedIds.TryPushBack(id);
        } else {
            existingSaved = true;
        }

        return Result<void>::Success();
    };
    // 고친 다른 에셋을 저장한다(기존 파일 — 기록은 그대로, 실패는 기존 파일 단계의 되돌리기).
    auto saveEdited = [&]() noexcept -> Result<void> {
        for (AssetId id : edited) {
            AssetDiagnostic diagnostic;
            (void)set_.MarkDirty(id);
            Result<void> saved = reserveWarnings(id);
            if (saved) {
                saved = set_.Save(id, lock, save, warnings, &diagnostic);
            } else {
                diagnostic.error = saved.Error();
                diagnostic.asset = id;
            }

            if (!saved) {
                return rollback(diagnostic);
            }

            existingSaved = true;
            ++editedSaved;
        }

        return Result<void>::Success();
    };
    // 독립 에셋을 기록 없이 저장한다(Docs/Design/Font 14.3절 — 새 파일이라 실패하면 함께 지운다).
    auto saveCompanions = [&]() noexcept -> Result<void> {
        for (current = 0; current < runs.Size(); ++current) {
            for (const MadeCompanion& made : runs[current]->context->Companions()) {
                if (auto saved = saveOne(made.id, {}, AssetId{}, true); !saved) {
                    return saved;
                }
            }
        }

        return Result<void>::Success();
    };
    // 저장 순서(7.1절 19 A2f3d·20 A2f4): 새 비주 출력 → 새 주 출력 → 독립 에셋 → 고친 다른 에셋 →
    // 기존 비주 출력 → 기존 주 출력(무리 안에서는 구성원 순서·Output 순서). 새 파일을 먼저 써서
    // 교체한 기존 파일이 없는 새 파일을 가리키는 일이 없게 하고, 고친 에셋(스켈레톤 본 등)은 그것에
    // 기대는 기존 출력보다 먼저, 주 출력(소유 기록 — 출력 목록)은 그 무리의 출력 뒤에 쓴다.
    constexpr int SavePasses = 4;
    constexpr int FirstExistingPass = 2;
    for (int pass = 0; pass < SavePasses; ++pass) {
        if (pass == FirstExistingPass) {
            if (auto saved = saveCompanions(); !saved) {
                return saved;
            }

            if (auto saved = saveEdited(); !saved) {
                return saved;
            }
        }

        const bool fresh = pass < FirstExistingPass;
        const bool mains = pass == 1 || pass == 3;
        for (current = 0; current < runs.Size(); ++current) {
            ImportRun& run = *runs[current];
            for (const MadeOutput& made : run.context->Outputs()) {
                if (!made.used || made.created != fresh || made.key.IsEmpty() != mains) {
                    continue;
                }

                if (mains) {
                    if (auto saved =
                            saveOne(made.id, run.ownedRecord.View(), AssetId{}, made.created);
                        !saved) {
                        return saved;
                    }

                    run.mainSaved = true;
                    continue;
                }

                ImportRecordInput reference;
                reference.owner = run.mainId;
                auto record = WriteImportRecord(allocator, made.id, reference);
                if (!record) {
                    AssetDiagnostic diagnostic;
                    diagnostic.error = record.Error();
                    diagnostic.asset = made.id;
                    return rollback(diagnostic);
                }

                if (auto saved = saveOne(made.id, record.Value().View(), run.mainId, made.created);
                    !saved) {
                    return saved;
                }
            }
        }
    }

    // 전파한 묶음 에셋을 원소 뒤에 저장한다(기존 파일 — 실패는 다른 기존 출력과 같은 되돌리기).
    for (AssetId id : propagated) {
        // 고친 에셋 단계에서 이미 저장했다.
        bool already = false;
        for (AssetId one : edited) {
            already = already || one == id;
        }

        if (already) {
            continue;
        }

        AssetDiagnostic diagnostic;
        (void)set_.MarkDirty(id);
        Result<void> saved = reserveWarnings(id);
        if (saved) {
            saved = set_.Save(id, lock, save, warnings, &diagnostic);
        } else {
            diagnostic.error = saved.Error();
            diagnostic.asset = id;
        }

        if (!saved) {
            return rollback(diagnostic);
        }

        existingSaved = true;
    }

    // 구성원 경고를 넘긴다(자리는 저장 전에 잡았다).
    if (warnings != nullptr) {
        for (const UniquePtr<ImportRun>& run : runs) {
            for (const EditorWarning& warning : run->pending) {
                (void)warnings->TryPushBack(warning);
            }
        }
    }

    // 이번에 연 패키지(출력·그 의존·OpenAsset 대상)를 닫는다 — 저장한 깨끗한 패키지이고 원래 열려
    // 있던 패키지는 그것들을 참조할 수 없다(열기는 기존 패키지의 미해결 import를 다시 묶지 않는다).
    // 열린 채 두면 같은 서비스의 다음 재임포트가 Busy다(7.1절 18 A2f2a). 닫기 실패(할당·Discard)는
    // 성공을 바꾸지 않는다 — 저장은 끝났고, 남은 패키지는 열린 채다(호출자가 Close한다).
    closeOpened();
    for (const UniquePtr<ImportRun>& run : runs) {
        run->result->id = run->mainId;
    }

    return Result<void>::Success();
}

} // namespace rocks
