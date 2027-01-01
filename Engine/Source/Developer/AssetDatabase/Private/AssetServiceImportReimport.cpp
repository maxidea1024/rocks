#include "AssetDatabaseInternal.h"
#include "AssetImportFailure.h"
#include "AssetImportRoles.h"
#include "AssetImportRun.h"
#include "EditorPackageReferences.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

// 재임포트의 판정이다(Docs/Design/AssetSystem 7.1절 18 A2f2a): 기록 임포터·원본·기존 출력.
namespace rocks {

namespace {

using asset_database_detail::FailImport;
using asset_database_detail::FixedRoleOf;
using asset_database_detail::IsOutputKey;
using asset_database_detail::OrderImportRoles;
using asset_database_detail::WasOpenBefore;

} // namespace

Result<void> AssetService::FindRecordedImporter(Guid importerId, uint32 version, AssetId mainId,
                                                AssetImporter*& importer,
                                                AssetDiagnostic* failure) noexcept {
    importer = importers_ != nullptr ? importers_->FindById(importerId) : nullptr;
    if (importer == nullptr) {
        return FailImport<void>(failure, AssetDiagnosticCode::UnsupportedSourceFormat,
                                ErrorCode::Unsupported, mainId);
    }

    if (version > importer->Info().version) {
        return FailImport<void>(failure, AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported,
                                mainId);
    }

    return Result<void>::Success();
}

Result<void> AssetService::JudgeIndexedReimport(const AssetIndexEntry& main,
                                                Span<const AssetId> before, bool hasSources,
                                                AssetImporter*& importer,
                                                AssetDiagnostic* failure) noexcept {
    const AssetId mainId = main.id;
    if (main.importRecord.IsAbsent() && hasSources && importers_ != nullptr) {
        importer = importers_->FindFiller(main.type);
        if (importer != nullptr) {
            return WasOpenBefore(before, mainId)
                       ? FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::Busy,
                                          mainId)
                       : Result<void>::Success();
        }
    }

    if (!main.importRecord.CanReimport(mainId)) {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = ErrorCode::InvalidArgument;
            failure->asset = mainId;
            failure->related = main.importRecord.present ? main.importRecord.owner : AssetId{};
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (WasOpenBefore(before, mainId)) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::Busy, mainId);
    }

    if (auto chosen =
            FindRecordedImporter(main.importRecord.importerId, main.importRecord.importerVersion,
                                 mainId, importer, failure);
        !chosen) {
        return chosen;
    }

    // 기록 출력(주 출력 말고): 색인에 없으면(지워짐) 새 출력으로, 있으면 같은 id 하나·읽기 전용
    // 아님·이 owner의 참조 기록·열려 있지 않음.
    for (AssetId output : main.importRecord.outputs) {
        if (output == mainId) {
            continue;
        }

        auto found = index_.FindById(output);
        if (!found && found.Error() == ErrorCode::NotFound) {
            continue;
        }

        if (!found) {
            return FailImport<void>(failure, AssetDiagnosticCode::DuplicateAssetId, found.Error(),
                                    output);
        }

        const AssetIndexEntry& other = *found.Value();
        if (other.readOnly) {
            return FailImport<void>(failure, AssetDiagnosticCode::NewerVersion,
                                    ErrorCode::Unsupported, output);
        }

        if (!other.importRecord.present || other.importRecord.owner != mainId) {
            if (failure != nullptr) {
                *failure = AssetDiagnostic{};
                failure->error = ErrorCode::InvalidArgument;
                failure->asset = output;
                failure->related = mainId;
            }

            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (WasOpenBefore(before, output)) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::Busy, output);
        }
    }

    return Result<void>::Success();
}

Result<void> AssetService::MakeFirstRecord(ImportRun& run, TypeId type,
                                           const AssetImporter& importer,
                                           AssetDiagnostic* failure) noexcept {
    const AssetImporterInfo& info = importer.Info();
    ImportRecord& record = run.recorded;
    record.owner = run.mainId;
    record.importerId = info.id;
    record.importerVersion = info.version;
    Result<void> step = record.importerName.TryAssign(info.name);
    if (step) {
        ImportOutput output(*allocator_);
        output.asset = run.mainId;
        output.type = type;
        step = record.outputs.TryPushBack(rocks::Move(output));
    }

    return step ? Result<void>::Success()
                : FailImport<void>(failure, AssetDiagnosticCode::None, step.Error(), run.mainId);
}

Result<void> AssetService::CheckRecordedReferences(ImportRun& run,
                                                   AssetDiagnostic* failure) noexcept {
    const Span<const ImportOutput> outputs = run.recorded.outputs.View();
    for (const ImportOutput& target : outputs) {
        if (set_.Find(target.asset) != nullptr) {
            continue;
        }

        if (auto found = index_.FindById(target.asset);
            found || found.Error() != ErrorCode::NotFound) {
            continue;
        }

        if (auto added = run.lostOutputs.TryPushBack(target.asset); !added) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, added.Error(), run.mainId);
        }
    }

    for (const ImportOutput& holder : outputs) {
        if (auto allowed = run.AllowLostReferences(holder.asset); !allowed) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, allowed.Error(),
                                    run.mainId);
        }
    }

    // 그 밖의 미해결 import가 있으면 저장할 수 없다(asset-set과 같다 — 복제·ID 수정과 같은 규칙).
    AssetDiagnostic diagnostic;
    auto checked = editor_package_detail::CheckReferences(*allocator_, set_.Registry(),
                                                          set_.Access(), *set_.Find(run.mainId),
                                                          run.lostReferences.View(), diagnostic);
    if (!checked && failure != nullptr) {
        *failure = diagnostic;
    }

    return checked;
}

Result<void> AssetService::PrepareReimport(ImportRun& run, Span<const AssetId> before, bool open,
                                           Array<EditorWarning>* warnings,
                                           AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    const AssetImportGroupMember& member = *run.member;
    const Span<const AssetImportSourceInput> overrides = member.sources;
    AssetImporter* named = nullptr;
    if (!member.importer.IsEmpty()) {
        if (!open) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        named = importers_ != nullptr ? importers_->FindByName(member.importer) : nullptr;
        if (named == nullptr) {
            return FailImport<void>(failure, AssetDiagnosticCode::UnsupportedSourceFormat,
                                    ErrorCode::NotFound);
        }
    }

    auto parsed = layout_->ParsePath(member.path);
    if (!parsed) {
        return FailImport<void>(failure,
                                parsed.Error() == ErrorCode::InvalidArgument
                                    ? AssetDiagnosticCode::InvalidPath
                                    : AssetDiagnosticCode::None,
                                parsed.Error());
    }

    auto entry = index_.FindByPath(parsed.Value());
    if (!entry) {
        return FailImport<void>(failure,
                                entry.Error() == ErrorCode::AlreadyExists
                                    ? AssetDiagnosticCode::DuplicatePath
                                    : AssetDiagnosticCode::None,
                                entry.Error());
    }

    // 주 출력: 같은 id 하나·읽기 전용 아님·소유 기록·열려 있지 않음.
    const AssetIndexEntry& main = *entry.Value();
    const AssetId mainId = main.id;
    run.mainId = mainId;
    if (main.duplicateId) {
        return FailImport<void>(failure, AssetDiagnosticCode::DuplicateAssetId,
                                ErrorCode::AlreadyExists, mainId);
    }

    if (main.readOnly) {
        return FailImport<void>(failure, AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported,
                                mainId);
    }

    // 쓰기 보호 마운트(편집기의 `/Engine`)의 출력은 저장할 수 없다(MaterialEditor 5.7절 ME1b4).
    if (set_.ProtectsMount(layout_->MountOf(parsed.Value()))) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::PermissionDenied,
                                mainId);
    }

    // 열린 채 재임포트는 기록·출력을 연 패키지에서 판정한다(디스크 색인은 저장하지 않은 앞선
    // 재임포트를 모른다 — MeshEditor 10.10절 2).
    AssetImporter* importer = nullptr;
    if (!open) {
        if (auto judged =
                JudgeIndexedReimport(main, before, !overrides.IsEmpty(), importer, failure);
            !judged) {
            return judged;
        }
    }

    auto aliases = Aliases(main.mount, failure);
    if (!aliases) {
        return Result<void>::Failure(aliases.Error());
    }

    if (auto loaded = run.roots.Load(*files_, failure); !loaded) {
        return loaded;
    }

    // 주 출력을 열어 온전한 기록을 읽는다(실패하면 묶음이 이번에 연 것을 닫는다).
    if (auto opened = set_.Open(mainId, warnings, failure); !opened) {
        return Result<void>::Failure(opened.Error());
    }

    const EditorPackageInfo* mainInfo = set_.Find(mainId);
    // 기록 없는 에셋의 첫 임포트다(7.1절 32). 닫힌 채면 색인이 임포터를 골랐다.
    const bool unrecorded = mainInfo->importRecord.IsEmpty();
    if (open && unrecorded) {
        if (!overrides.IsEmpty() && importers_ != nullptr) {
            importer = named != nullptr ? named : importers_->FindFiller(main.type);
        }

        if (importer == nullptr) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                    mainId);
        }

        if (importer->Info().outputType != main.type) {
            return FailImport<void>(failure, AssetDiagnosticCode::TypeMismatch,
                                    ErrorCode::InvalidArgument, mainId);
        }
    }

    const bool first = unrecorded && (open || !main.importRecord.present);
    if (first) {
        if (auto made = MakeFirstRecord(run, main.type, *importer, failure); !made) {
            return made;
        }
    } else {
        // 색인 뒤에 밖에서 기록이 생겼다. 다른 에셋의 출력일 수 있어 덮지 않는다.
        if (!open && !main.importRecord.present) {
            return FailImport<void>(failure, AssetDiagnosticCode::ExternalModification,
                                    ErrorCode::StaleHandle, mainId);
        }

        auto record = ReadImportRecord(allocator, mainId, mainInfo->importRecord.View());
        if (!record) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, record.Error(), mainId);
        }

        run.recorded = rocks::Move(record.Value());
    }

    const ImportRecord& recorded = run.recorded;
    // 판정은 색인 요약으로 했다 — 파일 기록이 그 요약과 다르면(색인 뒤 밖에서 바뀜) 판정하지 않은
    // 출력을 열 수 있으므로 거부한다(Open의 다른 id와 같은 ExternalModification / StaleHandle).
    // owner는 따로 보지 않는다 — 소유 기록이 아니게 바뀌면 임포터 id가 비어 다르다.
    // 열린 채 재임포트는 색인과 견주지 않고 연 기록으로 같은 판정을 한다(파일이 밖에서 바뀌었는지는
    // CheckWritable이 지문으로 본다).
    if (first) {
        // 방금 만든 기록이라 견줄 것이 없다.
    } else if (open) {
        if (!recorded.OwnedBy(mainId)) {
            auto refused = FailImport<void>(failure, AssetDiagnosticCode::None,
                                            ErrorCode::InvalidArgument, mainId);
            if (failure != nullptr) {
                failure->related = recorded.owner;
            }

            return refused;
        }

        if (auto chosen = FindRecordedImporter(recorded.importerId, recorded.importerVersion,
                                               mainId, importer, failure);
            !chosen) {
            return chosen;
        }

        // 다른 임포터가 넣은 에셋의 원본과 옵션은 이 임포터의 것이 아니다.
        if (named != nullptr && named != importer) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::Unsupported,
                                    mainId);
        }
    } else {
        bool same = recorded.importerId == main.importRecord.importerId &&
                    recorded.importerVersion == main.importRecord.importerVersion &&
                    recorded.outputs.Size() == main.importRecord.outputs.Size();
        for (usize index = 0; same && index < recorded.outputs.Size(); ++index) {
            same = recorded.outputs[index].asset == main.importRecord.outputs[index];
        }

        if (!same) {
            return FailImport<void>(failure, AssetDiagnosticCode::ExternalModification,
                                    ErrorCode::StaleHandle, mainId);
        }
    }

    if (auto resolved = CheckRecordedReferences(run, failure); !resolved) {
        return resolved;
    }

    // 원본(7.1절 18·19 A2f3b): 기록 역할은 임포터 역할 규칙에 맞아야 한다(임포터 버전이 역할을
    // 바꿨으면 InvalidImportOption — 다시 임포트한다). replaceSources면 overrides가 새 원본 전체다
    // (새 임포트와 같은 역할 규칙 — 기록 원본은 버린다), 아니면 기록 원본을 루트로 풀고 overrides가
    // 같은 역할만 바꾼다. 미리 보는 임포터는 기록에 없는 역할도 받고(문서가 가리키는지는
    // InspectSources가 본다), 역할 없는 원본 하나는 고정 역할을 바꾼다(MeshEditor 10.12절 5).
    // 문맥 순서는 고정 역할 → 접두 역할(byte 순)이다.
    const AssetImporterInfo& info = importer->Info();
    Array<usize> order(allocator);
    usize badRole = 0;
    const bool single = overrides.Size() == 1 && overrides[0].role.IsEmpty();
    if (member.replaceSources || first) {
        // 역할 없는 원본 하나(`--source=`)는 유일한 고정 역할이다(고정 역할이 하나일 때만 —
        // 가변만 받는 임포터는 고정 역할이 없다).
        const StringView defaultRole = DefaultImportSourceRole;
        const StringView onlyRole = info.variableSourcesOnly ? StringView()
                                    : info.roles.IsEmpty()   ? defaultRole
                                    : info.roles.Size() == 1 ? info.roles[0]
                                                             : StringView();
        if (overrides.IsEmpty() || (single && onlyRole.IsEmpty())) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                    ErrorCode::InvalidArgument, mainId);
        }

        const auto roleAt = [&](usize at) noexcept {
            return single ? onlyRole : overrides[at].role;
        };
        auto checked = OrderImportRoles(allocator, info, overrides.Size(), roleAt, order, badRole);
        if (!checked) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, checked.Error(), mainId);
        }

        if (!checked.Value()) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                    ErrorCode::InvalidArgument, mainId, badRole);
        }

        if (auto reserved = run.ordered.TryReserve(order.Size()); !reserved) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error(), mainId);
        }

        for (usize index : order) {
            (void)run.ordered.TryPushBack(
                AssetImportSourceInput{roleAt(index), overrides[index].path});
        }
    } else {
        auto checked = OrderImportRoles(
            allocator, info, recorded.sources.Size(),
            [&](usize at) noexcept { return recorded.sources[at].role.View(); }, order, badRole);
        if (!checked) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, checked.Error(), mainId);
        }

        if (!checked.Value() ||
            (single && ((recorded.sources.Size() != 1 && !info.inspectsSource) ||
                        info.variableSourcesOnly))) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                    ErrorCode::InvalidArgument, mainId);
        }

        for (usize index = 0; index < overrides.Size() && !single; ++index) {
            bool known = false;
            for (const ImportSource& source : recorded.sources) {
                known = known || source.role.View() == overrides[index].role;
            }

            if (!known && (!info.inspectsSource || overrides[index].role.IsEmpty())) {
                return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                        ErrorCode::InvalidArgument, mainId, index);
            }
        }

        // 기록에서 푼 경로는 resolved에 둔다(ordered가 그 문자열을 가리킨다 — 미리 잡아 옮기지
        // 않는다).
        if (auto reserved = run.resolved.TryReserve(order.Size()); !reserved) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error(), mainId);
        }

        if (auto reserved = run.ordered.TryReserve(order.Size()); !reserved) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error(), mainId);
        }

        for (usize index : order) {
            const ImportSource& source = recorded.sources[index];
            // 문서가 가리키는 파일의 역할인지다(고정 역할이 아니다).
            const bool external = info.inspectsSource && source.role.View() != FixedRoleOf(info);
            StringView chosen{};
            for (const AssetImportSourceInput& override : overrides) {
                const bool same = single ? !external : override.role == source.role.View();
                chosen = same ? override.path : chosen;
            }

            if (chosen.IsEmpty()) {
                String path(allocator);
                if (auto unpacked =
                        run.roots.Resolve(source.root.View(), source.relativePath.View(), path);
                    !unpacked) {
                    // 문서가 가리키는 파일의 옛 위치를 풀 수 없으면 없는 파일이다(지금 문서로 다시
                    // 찾는다).
                    if (external && unpacked.Error() != ErrorCode::OutOfMemory) {
                        continue;
                    }

                    return FailImport<void>(failure,
                                            unpacked.Error() == ErrorCode::NotFound
                                                ? AssetDiagnosticCode::MissingSource
                                                : AssetDiagnosticCode::InvalidSource,
                                            unpacked.Error(), mainId, index);
                }

                (void)run.resolved.TryPushBack(rocks::Move(path));
                chosen = run.resolved[run.resolved.Size() - 1].View();
            }

            (void)run.ordered.TryPushBack(AssetImportSourceInput{source.role.View(), chosen});
        }
    }

    // 문서가 가리키는 외부 원본을 다시 모은다(MeshEditor 10.12절 5). 역할 없는 원본 하나는 주
    // 원본만 바꾼다.
    run.importer = importer;
    if (auto inspected = InspectSources(
            run, single ? Span<const AssetImportSourceInput>() : overrides, false, failure);
        !inspected) {
        return inspected;
    }

    // 기존 출력을 연다(주 출력은 빈 key — 기록 key·타입, 경로는 지금 색인 경로).
    // 옛 소유 기록의 태그를 임포터에 보인다(recorded는 실행이 끝날 때까지 산다 — A2f3a).
    run.previousTags = recorded.tags.View();
    run.recordedOptions = recorded.options.View();
    if (auto reserved = run.existing.TryReserve(recorded.outputs.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error(), mainId);
    }

    run.aliases = aliases.Value();
    if (open) {
        if (auto gathered = CollectOpenOutputs(run, main, warnings, failure); !gathered) {
            return gathered;
        }

        run.path.Emplace(rocks::Move(parsed.Value()));
        return Result<void>::Success();
    }

    for (const ImportOutput& output : recorded.outputs) {
        auto found = output.asset == mainId ? Result<const AssetIndexEntry*>::Success(&main)
                                            : index_.FindById(output.asset);
        if (!found) {
            continue;
        }

        // 기록 타입은 그 패키지의 대표 타입이어야 한다(손 편집·손상 기록 — 임포터가 Output(key,
        // T)로 받은 객체가 T가 아니면 안 된다).
        if (found.Value()->type != output.type) {
            return FailImport<void>(failure, AssetDiagnosticCode::TypeMismatch,
                                    ErrorCode::TypeMismatch, output.asset);
        }

        auto opened = set_.Open(output.asset, warnings, failure);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        ImportRun::Existing existing(allocator);
        Result<void> step = existing.key.TryAssign(output.outputKey.View());
        if (step) {
            step = existing.path.TryAssign(found.Value()->path.View());
        }

        if (!step) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, step.Error(), mainId);
        }

        // Open은 패키지를 준다 — 임포터에는 대표 에셋(이름 빈 자식 — 패키지에 늘 있다)을 준다.
        existing.id = output.asset;
        existing.type = output.type;
        existing.asset = set_.Registry().FindChild(set_.Access(), opened.Value(), "").Value();
        (void)run.existing.TryPushBack(rocks::Move(existing));
    }

    // 이 owner를 가리키는 참조 기록의 고아 출력(`<주 경로>_<key>` — 앞선 임포트가 기존 파일을
    // 교체한 뒤 실패해 남긴 새 출력, 7.1절 19 A2f3d)도 기존 출력으로 더한다: 임포터가 같은 key를
    // 청하면 그 패키지를 다시 쓰고(아니면 OrphanedOutput 경고), 같은 경로 점유(DuplicatePath)로
    // 다시 실행이 막히지 않는다(수렴한다). 후보는 색인의 owner 표로 찾는다(O(log N + 후보) —
    // 재임포트마다 색인 전체를 훑지 않는다). 경로 검사를 먼저 하고 기록 출력 대조는 후보에만 한다.
    Array<const AssetIndexEntry*> referencing(allocator);
    if (auto found = index_.FindByOwner(mainId, referencing); !found) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, found.Error(), mainId);
    }

    const StringView mainPath = main.path.View();
    for (const AssetIndexEntry* entry : referencing) {
        const AssetIndexEntry& candidate = *entry;
        const StringView path = candidate.path.View();
        if (candidate.id == mainId || candidate.duplicateId ||
            path.ByteCount() <= mainPath.ByteCount() + 1 ||
            !path.StartsWith(mainPath, StringComparison::CaseSensitive) ||
            path.Data()[mainPath.ByteCount()] != '_') {
            continue;
        }

        const StringView key =
            path.SliceBytes(mainPath.ByteCount() + 1, path.ByteCount() - mainPath.ByteCount() - 1);
        bool listed = !IsOutputKey(key);
        for (const ImportOutput& output : recorded.outputs) {
            listed = listed || output.asset == candidate.id;
        }

        if (listed) {
            continue;
        }

        // 기록 출력과 입양 출력의 합은 출력 상한 안이다(넘으면 기록 쓰기가 실패한다 — 그 전에
        // 거부한다, 한계: 고아를 asset-orphans-delete로 지운 뒤 다시 실행).
        if (run.existing.Size() >= MaxImporterOutputs) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::CapacityExceeded,
                                    candidate.id);
        }

        // 묶음 전에 열려 있으면 Busy(기록 출력과 같다), 읽기 전용이면 NewerVersion.
        if (WasOpenBefore(before, candidate.id)) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::Busy,
                                    candidate.id);
        }

        if (candidate.readOnly) {
            return FailImport<void>(failure, AssetDiagnosticCode::NewerVersion,
                                    ErrorCode::Unsupported, candidate.id);
        }

        auto opened = set_.Open(candidate.id, warnings, failure);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        ImportRun::Existing adopted(allocator);
        Result<void> step = adopted.key.TryAssign(key);
        if (step) {
            step = adopted.path.TryAssign(path);
        }

        if (step) {
            adopted.id = candidate.id;
            adopted.type = candidate.type;
            adopted.asset = set_.Registry().FindChild(set_.Access(), opened.Value(), "").Value();
            step = run.AllowLostReferences(candidate.id);
        }

        if (step) {
            step = run.existing.TryPushBack(rocks::Move(adopted));
        }

        if (!step) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, step.Error(), mainId);
        }
    }

    run.path.Emplace(rocks::Move(parsed.Value()));
    return Result<void>::Success();
}

} // namespace rocks
