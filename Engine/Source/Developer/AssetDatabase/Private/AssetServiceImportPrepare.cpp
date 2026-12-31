#include "AssetDatabaseInternal.h"
#include "AssetImportFailure.h"
#include "AssetImportRoles.h"
#include "AssetImportRun.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/FileError.h>
#include <Core/Text/Path.h>

// 새 임포트의 판정이다(Docs/Design/AssetSystem 7.1절 18 A2f1b): 경로·지정 id·임포터·원본.
namespace rocks {

namespace {

using asset_database_detail::FailImport;
using asset_database_detail::FailTakenId;
using asset_database_detail::FixedRoleOf;
using asset_database_detail::IsOutputKey;
using asset_database_detail::OrderImportRoles;

} // namespace

Result<void> AssetService::DiskPathFree(const LogicalPath& path, uint64 detail,
                                        AssetDiagnostic* failure) noexcept {
    String file(*allocator_);
    if (auto made = layout_->TryMakeFilePath(path, file); !made) {
        return FailImport<void>(failure,
                                made.Error() == ErrorCode::OutOfMemory
                                    ? AssetDiagnosticCode::None
                                    : AssetDiagnosticCode::InvalidPath,
                                made.Error(), {}, detail);
    }

    platform::FileInfo existing;
    const platform::FileStatus stat =
        files_->Stat(file.View().Data(), file.View().ByteCount(), existing);
    if (stat) {
        return FailImport<void>(failure, AssetDiagnosticCode::DuplicatePath,
                                ErrorCode::AlreadyExists, {}, detail);
    }

    if (stat.code != platform::FileCode::NotFound) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, FileErrorCode(stat), {},
                                detail);
    }

    return Result<void>::Success();
}

bool AssetService::RequestedIdTaken(AssetId id) noexcept {
    auto indexed = index_.FindById(id);
    if (indexed || indexed.Error() == ErrorCode::AlreadyExists || set_.Find(id) != nullptr) {
        return true;
    }

    for (const AssetIndexDiagnostic& diagnostic : index_.Diagnostics()) {
        if (diagnostic.asset == id) {
            return true;
        }
    }

    return false;
}

Result<void> AssetService::CheckRequestedIds(const ImportRun& run, const LogicalPath& path,
                                             const AssetAliasTable& aliases,
                                             AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    const AssetImportIds& ids = run.member->ids;
    // 출력 항목 규칙: 상한(MaxImporterOutputs는 주 출력을 포함한다), 키 규칙, 0 id, 대소문자만 다른
    // 키(출력 경로가 겹친다).
    constexpr usize MaxRequestedOutputs = MaxImporterOutputs - 1;
    if (ids.outputs.Size() > MaxRequestedOutputs) {
        return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                ErrorCode::InvalidArgument, {}, MaxRequestedOutputs);
    }

    for (usize index = 0; index < ids.outputs.Size(); ++index) {
        const AssetImportOutputId& requested = ids.outputs[index];
        bool valid = IsOutputKey(requested.key) && !requested.id.IsNull();
        for (usize other = 0; other < index && valid; ++other) {
            valid = !EqualsIgnoringAsciiCase(ids.outputs[other].key, requested.key);
        }

        if (!valid) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                    ErrorCode::InvalidArgument, {}, index);
        }
    }

    // 점유: RequestedIdTaken, 같은 요청의 다른 지정 id.
    const auto taken = [&](AssetId id) noexcept { return RequestedIdTaken(id); };
    if (!ids.main.IsNull() && taken(ids.main)) {
        return FailTakenId<void>(failure, ids.main);
    }

    for (usize index = 0; index < ids.outputs.Size(); ++index) {
        const AssetId id = ids.outputs[index].id;
        bool repeated = id == ids.main;
        for (usize other = 0; other < index; ++other) {
            repeated = repeated || ids.outputs[other].id == id;
        }

        if (repeated || taken(id)) {
            return FailTakenId<void>(failure, id);
        }
    }

    // 지정 출력 경로 `<path>_<key>`의 점유(별칭·색인·저장하지 않은 새 패키지·디스크 — 지정 키는
    // 반드시 만들어야 하므로 원본 전에 본다).
    for (usize index = 0; index < ids.outputs.Size(); ++index) {
        String text(allocator);
        Result<void> step = text.TryAppend(path.Text());
        if (step) {
            step = text.TryAppend("_");
        }

        if (step) {
            step = text.TryAppend(ids.outputs[index].key);
        }

        if (!step) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, step.Error());
        }

        auto output = ParseLogicalPath(allocator, text.View());
        if (!output) {
            return FailImport<void>(failure,
                                    output.Error() == ErrorCode::InvalidArgument
                                        ? AssetDiagnosticCode::InvalidPath
                                        : AssetDiagnosticCode::None,
                                    output.Error(), {}, index);
        }

        const LogicalPath& outputPath = output.Value();
        bool occupied = false;
        // 별칭이면 related = 별칭 대상(주 경로 판정과 같다).
        AssetId aliasTarget{};
        if (const usize alias = aliases.Find(outputPath.Key()); alias != AssetAliasNone) {
            occupied = true;
            aliasTarget = aliases.At(alias).asset;
        }

        if (auto indexed = index_.FindByPath(outputPath);
            indexed || indexed.Error() == ErrorCode::AlreadyExists) {
            occupied = true;
        }

        for (usize at = 0; at < set_.Count() && !occupied; ++at) {
            const EditorPackageInfo& open = set_.At(at);
            if (!open.unsaved) {
                continue;
            }

            auto other = ParseLogicalPath(allocator, open.logicalPath.View());
            if (!other) {
                return FailImport<void>(failure, AssetDiagnosticCode::None, other.Error());
            }

            occupied = other.Value().Key() == outputPath.Key();
        }

        if (occupied) {
            auto failed = FailImport<void>(failure, AssetDiagnosticCode::DuplicatePath,
                                           ErrorCode::AlreadyExists, {}, index);
            if (failure != nullptr) {
                failure->related = aliasTarget;
            }

            return failed;
        }

        if (auto free = DiskPathFree(outputPath, index, failure); !free) {
            return free;
        }
    }

    return Result<void>::Success();
}

Result<void> AssetService::NewPathFree(const LogicalPath& path, const AssetAliasTable& aliases,
                                       AssetDiagnostic* failure) noexcept {
    if (const usize alias = aliases.Find(path.Key()); alias != AssetAliasNone) {
        auto failed =
            FailImport<void>(failure, AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
        if (failure != nullptr) {
            failure->related = aliases.At(alias).asset;
        }

        return failed;
    }

    if (auto indexed = index_.FindByPath(path);
        indexed || indexed.Error() == ErrorCode::AlreadyExists) {
        return FailImport<void>(failure, AssetDiagnosticCode::DuplicatePath,
                                ErrorCode::AlreadyExists);
    }

    for (usize index = 0; index < set_.Count(); ++index) {
        const EditorPackageInfo& open = set_.At(index);
        if (!open.unsaved) {
            continue;
        }

        auto other = ParseLogicalPath(*allocator_, open.logicalPath.View());
        if (!other) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, other.Error());
        }

        if (other.Value().Key() == path.Key()) {
            return FailImport<void>(failure, AssetDiagnosticCode::DuplicatePath,
                                    ErrorCode::AlreadyExists);
        }
    }

    // 색인 밖 디스크 파일(읽지 못하는 옛 판 등 — 저장 단계 PlanNewTarget도 경쟁 대비로 다시 본다).
    return DiskPathFree(path, 0, failure);
}

Result<void> AssetService::PrepareImport(ImportRun& run, AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    const AssetImportGroupMember& member = *run.member;
    const Span<const AssetImportSourceInput> sources = member.sources;
    if (sources.IsEmpty() || member.replaceSources) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto parsed = layout_->ParsePath(member.path);
    if (!parsed) {
        return FailImport<void>(failure,
                                parsed.Error() == ErrorCode::InvalidArgument
                                    ? AssetDiagnosticCode::InvalidPath
                                    : AssetDiagnosticCode::None,
                                parsed.Error());
    }

    // 쓰기 보호 마운트(편집기의 `/Engine`)에는 새 출력을 만들 수 없다(EditorPackageSet::Create가
    // 거부한다 — 원본을 읽기 전에 본다, MaterialEditor 5.7절 ME1b4).
    if (set_.ProtectsMount(layout_->MountOf(parsed.Value()))) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    auto aliases = Aliases(layout_->MountOf(parsed.Value()), failure);
    if (!aliases) {
        return Result<void>::Failure(aliases.Error());
    }

    // 주 경로 점유를 원본을 읽기 전에 본다(큰 원본을 헛되이 읽지 않게 — 7.1절 22 A2g).
    if (auto free = NewPathFree(parsed.Value(), *aliases.Value(), failure); !free) {
        return free;
    }

    if (auto checked = CheckRequestedIds(run, parsed.Value(), *aliases.Value(), failure);
        !checked) {
        return checked;
    }

    // 임포터: 이름 또는 원본 확장자의 기본(원본이 여럿이면 모두 같아야 한다). 미리 보는 임포터는
    // 고정 역할 원본의 확장자로만 고른다(접두 역할은 문서가 가리키는 다른 형식의 파일이다 —
    // MeshEditor 10.12절 3).
    AssetImporter* chosen = nullptr;
    if (importers_ == nullptr) {
        return FailImport<void>(failure, AssetDiagnosticCode::UnsupportedSourceFormat,
                                ErrorCode::Unsupported);
    }

    if (!member.importer.IsEmpty()) {
        chosen = importers_->FindByName(member.importer);
        if (chosen == nullptr) {
            return FailImport<void>(failure, AssetDiagnosticCode::UnsupportedSourceFormat,
                                    ErrorCode::NotFound);
        }
    } else {
        auto defaultOf = [&](const AssetImportSourceInput& source) noexcept {
            auto extension = Path::Extension(source.path);
            return extension ? importers_->FindByExtension(extension.Value()) : nullptr;
        };
        for (const AssetImportSourceInput& source : sources) {
            AssetImporter* found = defaultOf(source);
            if (found != nullptr && found->Info().inspectsSource &&
                source.role == FixedRoleOf(found->Info())) {
                chosen = found;
                break;
            }
        }

        for (usize index = 0;
             index < sources.Size() && (chosen == nullptr || !chosen->Info().inspectsSource);
             ++index) {
            AssetImporter* found = defaultOf(sources[index]);
            if (found == nullptr || (chosen != nullptr && found != chosen)) {
                return FailImport<void>(failure, AssetDiagnosticCode::UnsupportedSourceFormat,
                                        ErrorCode::Unsupported, {}, index);
            }

            chosen = found;
        }
    }

    const AssetImporterInfo& info = chosen->Info();
    // 역할: 고정 역할 정확히 한 번씩 + 접두 역할(A2f3b), 문맥은 고정 → 접두(byte 순).
    Array<usize> order(allocator);
    usize badRole = 0;
    auto roleCheck = OrderImportRoles(
        allocator, info, sources.Size(), [&](usize at) noexcept { return sources[at].role; }, order,
        badRole);
    if (!roleCheck) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, roleCheck.Error());
    }

    if (!roleCheck.Value()) {
        return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                ErrorCode::InvalidArgument, {}, badRole);
    }

    // 지정 id(7.1절 22 A2g — 판정은 CheckRequestedIds가 했다), 없으면 새 id.
    auto mainId =
        member.ids.main.IsNull() ? AssetId::TryNew() : Result<AssetId>::Success(member.ids.main);
    if (!mainId) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, mainId.Error());
    }

    if (auto loaded = run.roots.Load(*files_, failure); !loaded) {
        return loaded;
    }

    // 원본을 판정 순서(고정 → 접두)로 둔다.
    if (auto reserved = run.ordered.TryReserve(order.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    for (usize index : order) {
        (void)run.ordered.TryPushBack(sources[index]);
    }

    run.path.Emplace(rocks::Move(parsed.Value()));
    run.mainId = mainId.Value();
    run.importer = chosen;
    run.aliases = aliases.Value();
    return InspectSources(run, sources, member.importer.IsEmpty(), failure);
}

} // namespace rocks
