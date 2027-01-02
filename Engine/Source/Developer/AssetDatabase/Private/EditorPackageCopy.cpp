#include "AssetDatabaseInternal.h"
#include "EditorPackageReferences.h"
#include "EditorPackageSetInternal.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/WorldObjectSoftReferenceCheck.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/FileError.h>
#include <Core/Optional.h>

// 에디터 패키지 집합의 사본 쓰기·사본으로 열기다(Docs/Design/RocksStrata/19-EditDocuments.ko.md
// 19.7절·19.9절 6·7 — 자동 저장과 복구, ST4e4a).
namespace rocks {

namespace {

// 사본 쓰기의 모든 출구에서 저장 필드를 되돌린다(Write를 부른 뒤에만 — EditorCopyFields 계약).
class CopyFieldsRestore final {
public:
    CopyFieldsRestore(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access) {
    }

    CopyFieldsRestore(const CopyFieldsRestore&) = delete;
    CopyFieldsRestore& operator=(const CopyFieldsRestore&) = delete;

    ~CopyFieldsRestore() {
        if (fields_ != nullptr) {
            fields_->Restore(registry_, access_, asset_);
        }
    }

    void Arm(EditorCopyFields* fields, ObjectHandle asset) noexcept {
        fields_ = fields;
        asset_ = asset;
    }

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    EditorCopyFields* fields_ = nullptr;
    ObjectHandle asset_{};
};

} // namespace

Result<void> EditorPackageSet::WriteCopy(AssetId id, StringView absolutePath,
                                         EditorCopyFields* fields, Array<EditorWarning>* warnings,
                                         AssetDiagnostic* failure) noexcept {
    return WriteCopyAs(id, AssetId{}, absolutePath, fields, warnings, failure);
}

Result<void> EditorPackageSet::WriteAliasCopy(AssetId id, AssetId alias, StringView absolutePath,
                                              Array<EditorWarning>* warnings,
                                              AssetDiagnostic* failure) noexcept {
    if (alias.IsNull() || alias == id) {
        return editor_package_detail::EditorFail<void>(
            failure, editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                             ErrorCode::InvalidArgument, id));
    }

    return WriteCopyAs(id, alias, absolutePath, nullptr, warnings, failure);
}

Result<usize> EditorPackageSet::FindCopySource(AssetId id, StringView absolutePath,
                                               AssetDiagnostic* failure) const noexcept {
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<usize>(
            failure, editor_package_detail::EditorDiagnostic(code, error, id));
    };
    if (registry_.Get() == nullptr || config_.hooks == nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 경로: 비지 않고 부모가 있으며('/') 어느 Content 아래도 아니다(byte 비교).
    bool hasParent = false;
    for (usize at = 0; at < absolutePath.ByteCount(); ++at) {
        hasParent = hasParent || absolutePath.Data()[at] == '/';
    }

    bool underContent = false;
    // Content 아래 사본은 색인·열기에 섞인다.
    for (usize index = 0; index < config_.layout->MountCount(); ++index) {
        const StringView content = config_.layout->ContentDirectory(AssetMountAt(index));
        underContent =
            underContent ||
            (!content.IsEmpty() && asset_database_detail::IsSameOrUnder(absolutePath, content));
    }

    if (!hasParent || underContent) {
        return fail(AssetDiagnosticCode::InvalidPath, ErrorCode::InvalidArgument);
    }

    if (creating_) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return fail(AssetDiagnosticCode::None, ErrorCode::NotFound);
    }

    const EditorPackageInfo& info = open_[at];
    // 파생 에셋은 레시피가 만드는 것이라 파일로 쓰지 않는다(24.6절).
    if (info.derived) {
        return fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    if (info.readOnly) {
        return fail(AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported);
    }

    return Result<usize>::Success(at);
}

Result<void> EditorPackageSet::CheckCopyReferences(const EditorPackageInfo& info,
                                                   AssetDiagnostic* failure) const noexcept {
    AssetDiagnostic diagnostic;
    if (auto checked = editor_package_detail::CheckReferences(*allocator_, *registry_, Access(),
                                                              info, {}, diagnostic);
        !checked) {
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::WriteCopyAs(AssetId id, AssetId alias, StringView absolutePath,
                                           EditorCopyFields* fields, Array<EditorWarning>* warnings,
                                           AssetDiagnostic* failure) noexcept {
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<void>(
            failure, editor_package_detail::EditorDiagnostic(code, error, id));
    };
    auto found = FindCopySource(id, absolutePath, failure);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const EditorPackageInfo& info = open_[found.Value()];

    // 읽지 않은 bulk는 원래 파일에서 읽는다: 파일이 열 때와 다르면 옛 내용이 없다(19.6절과 같은
    // 결정적 규칙 — 읽지 않은 bulk가 있을 때만 대조한다).
    {
        AssetDiagnostic lost;
        if (auto checked = CheckUnloadedBulk(info, lost); !checked) {
            return editor_package_detail::EditorFail<void>(failure, lost);
        }
    }

    // 저장 필드는 hook(Tags·Build 의존)과 직렬화가 보도록 먼저 쓰고, 출구에서 되돌린다.
    CopyFieldsRestore restore(*registry_, Access());
    if (fields != nullptr) {
        auto representative = registry_->FindChild(Access(), info.package, StringView());
        if (!representative) {
            return fail(AssetDiagnosticCode::None, representative.Error());
        }

        restore.Arm(fields, representative.Value());
        if (auto written = fields->Write(*registry_, Access(), representative.Value()); !written) {
            return fail(AssetDiagnosticCode::None, written.Error());
        }
    }

    // 저장 필드가 의존 목록을 새로 쓰므로(레벨) 그 뒤에 본다. 막히면 위의 되돌리기가 필드를
    // 되돌린다.
    if (auto checked = CheckCopyReferences(info, failure); !checked) {
        return checked;
    }

    return WriteCopyFile(info, alias, absolutePath, warnings, failure);
}

Result<void> EditorPackageSet::WriteDerivedCopy(
    AssetId id, AssetId alias, TypeId type,
    Result<void> (*fill)(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle made, void* user) noexcept,
    void* user, StringView absolutePath, Array<EditorWarning>* warnings,
    AssetDiagnostic* failure) noexcept {
    auto fail = [&](ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<void>(
            failure, editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None, error, id));
    };
    if (fill == nullptr || type == TypeId{} || alias.IsNull() || alias == id ||
        Find(alias) != nullptr) {
        return fail(ErrorCode::InvalidArgument);
    }

    auto found = FindCopySource(id, absolutePath, failure);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (auto checked = CheckCopyReferences(open_[found.Value()], failure); !checked) {
        return checked;
    }

    const ObjectAccessContext access = Access();
    ConstructionContext transaction(*registry_, access);
    auto package = NewPackage(transaction, alias, PackageKind::Editor);
    if (!package) {
        return fail(package.Error());
    }

    auto made = NewRepresentativeAsset(transaction, package.Value(), type);
    if (!made) {
        return fail(made.Error());
    }

    auto root = transaction.Commit();
    if (!root) {
        return fail(root.Error());
    }

    // 목록에 없는 패키지다. 쓰는 데 드는 값만 채운다.
    EditorPackageInfo info(*allocator_);
    info.id = alias;
    info.package = package.Value();
    creating_ = true;
    Result<void> written = fill(*registry_, access, made.Value(), user);
    creating_ = false;
    written = written ? WriteCopyFile(info, AssetId{}, absolutePath, warnings, failure)
                      : fail(written.Error());
    // 쓰지 못했어도 버린다. 남으면 같은 id로 다시 만들 수 없다.
    const Result<void> discarded = DiscardTemporary(info.package);
    return written && !discarded ? fail(discarded.Error()) : Move(written);
}

Result<void> EditorPackageSet::WriteCopyFile(const EditorPackageInfo& info, AssetId alias,
                                             StringView absolutePath,
                                             Array<EditorWarning>* warnings,
                                             AssetDiagnostic* failure) noexcept {
    const AssetId id = info.id;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<void>(
            failure, editor_package_detail::EditorDiagnostic(code, error, id));
    };
    SavePlan plan(*allocator_);
    plan.mount = info.mount;
    if (auto assigned = plan.target.TryAssign(absolutePath); !assigned) {
        return fail(AssetDiagnosticCode::None, assigned.Error());
    }

    // 이름만 바꾼 사본은 임포트의 출력이 아니다(기록의 owner·출력은 원래 id를 가리킨다).
    const bool isAlias = !alias.IsNull();
    AssetDiagnostic diagnostic;
    if (auto planned = PlanHookOutputs(
            info, isAlias ? alias : id,
            isAlias ? Span<const PackageDependencyEntry>() : info.importOwner.View(),
            isAlias ? Span<const uint8>() : info.importRecord.View(), {}, plan, diagnostic);
        !planned) {
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    // 경고 자리(NotDurable + 고아 정리 하나)를 먼저 잡는다(교체 뒤에 실패하지 않게).
    if (warnings != nullptr) {
        if (auto reserved = warnings->TryReserve(warnings->Size() + 2); !reserved) {
            return fail(AssetDiagnosticCode::None, reserved.Error());
        }
    }

    platform::FileSystem& files = *config_.files;
    String temp(*allocator_);
    if (auto made = editor_package_detail::EditorMakeTempPath(absolutePath, temp); !made) {
        return fail(AssetDiagnosticCode::None, made.Error());
    }

    if (auto made = platform::MakeDirectoryTree(
            files, absolutePath.Data(), editor_package_detail::EditorParentBytes(absolutePath));
        !made) {
        return fail(AssetDiagnosticCode::None, FileErrorCode(made));
    }

    // 저장과 같은 옵션이다(override 집합·World Soft 참조 거부 포함).
    PackageWriteOptions write;
    FillWriteOptions(info, plan, write);
    if (isAlias) {
        write.duplicateId = alias;
        write.importRecord = {};
    }

    Optional<WorldObjectSoftReferenceCheck> softCheck;
    if (config_.index != nullptr) {
        softCheck.Emplace(*config_.index, *config_.hooks);
        write.softReferenceCheck = &softCheck.Value();
    }

    editor_package_detail::PackageOverrides overrides(info.overrides);
    write.overrides = &overrides;
    PackageWriteResult result(*allocator_);
    PackageIndexView reread(*allocator_);
    if (auto written = WriteVerified(info, write, temp.View(), result, reread, diagnostic);
        !written) {
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    auto cleansFolder = BeginFolderCleanup(absolutePath);
    if (!cleansFolder) {
        DiscardTemporary(temp.View());
        return fail(AssetDiagnosticCode::None, cleansFolder.Error());
    }

    // 교체 뒤 할 일이 없다(정보·저장소·색인 그대로 — 실패하지 않는다).
    const platform::FileStatus replaced = files.Replace(
        temp.View().Data(), temp.View().ByteCount(), absolutePath.Data(), absolutePath.ByteCount());
    const bool notDurable = replaced.code == platform::FileCode::NotDurable;
    if (!replaced && !notDurable) {
        DiscardTemporary(temp.View());
        if (cleansFolder.Value()) {
            ForgetCleanedFolder(absolutePath);
        }

        return fail(AssetDiagnosticCode::None, FileErrorCode(replaced));
    }

    if (warnings != nullptr && notDurable) {
        EditorWarning warning;
        warning.kind = EditorWarningKind::NotDurable;
        warning.diagnostic = editor_package_detail::EditorDiagnostic(
            AssetDiagnosticCode::NotDurable, FileErrorCode(replaced), id);
        (void)warnings->TryPushBack(warning);
    }

    if (cleansFolder.Value()) {
        DeleteOrphans(id, absolutePath, warnings);
    }

    return Result<void>::Success();
}

Result<ObjectHandle> EditorPackageSet::OpenFromCopy(AssetId id, StringView copyPath,
                                                    const LogicalPath& path,
                                                    const PackageFingerprint* original,
                                                    Array<EditorWarning>* warnings,
                                                    AssetDiagnostic* failure) noexcept {
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<ObjectHandle>(
            failure, editor_package_detail::EditorDiagnostic(code, error, id));
    };
    if (registry_.Get() == nullptr || copyPath.IsEmpty()) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    if (creating_) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    // 복구는 먼저 닫는다(열린 패키지 위에 사본을 덮지 않는다).
    if (Find(id) != nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::AlreadyExists);
    }

    // 원래 파일 상태 대조(19.9절 7): 자동 저장 때와 같아야 연다.
    CopySource copy;
    copy.path = copyPath;
    auto found = config_.index->FindById(id);
    if (found) {
        const AssetIndexEntry& entry = *found.Value();
        if (entry.derived) {
            return fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
        }

        String target(*allocator_);
        const StringView content = config_.layout->ContentDirectory(entry.mount);
        Result<void> step = target.TryAssign(content);
        if (step) {
            step = target.TryAppend("/");
        }

        if (step) {
            step = target.TryAppend(entry.fileName.View());
        }

        if (!step) {
            return fail(AssetDiagnosticCode::None, step.Error());
        }

        PackageFingerprint fingerprint{};
        auto read = ReadFileFingerprint(target.View(), fingerprint);
        if (!read) {
            return fail(AssetDiagnosticCode::None, read.Error());
        }

        if (original == nullptr || read.Value() != EditorFileCheck::Same ||
            !(fingerprint == *original)) {
            return fail(AssetDiagnosticCode::StaleAutosave, ErrorCode::StaleHandle);
        }

        copy.fileName = entry.fileName.View();
        copy.mount = entry.mount;
        copy.fingerprint = fingerprint;
    } else if (found.Error() == ErrorCode::AlreadyExists) {
        return fail(AssetDiagnosticCode::DuplicateAssetId, ErrorCode::AlreadyExists);
    } else if (found.Error() != ErrorCode::NotFound) {
        return fail(AssetDiagnosticCode::None, found.Error());
    } else {
        // 그때 원래 파일이 있었는데 지금 색인에 없다(지워짐·옮겨짐).
        if (original != nullptr) {
            return fail(AssetDiagnosticCode::StaleAutosave, ErrorCode::StaleHandle);
        }

        // 새 패키지: 경로를 색인·열린 패키지가 점유하면 거부한다(Create와 같다).
        auto indexed = config_.index->FindByPath(path);
        if (indexed || indexed.Error() == ErrorCode::AlreadyExists) {
            return fail(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
        }

        auto occupied = FindPathOwner(path, id);
        if (!occupied) {
            return fail(AssetDiagnosticCode::None, occupied.Error());
        }

        if (!occupied.Value().IsNull()) {
            return fail(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
        }

        // 첫 저장이 만들 파일 경로가 OS 상한 안이어야 한다(Create와 같다 — InvalidPath).
        String file(*allocator_);
        if (auto made = config_.layout->TryMakeFilePath(path, file); !made) {
            return fail(made.Error() == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None
                                                               : AssetDiagnosticCode::InvalidPath,
                        made.Error());
        }

        copy.mount = config_.layout->MountOf(path);
        copy.logicalPath = path.Text();
        copy.unsaved = true;
    }

    return OpenEntry(id, warnings, failure, StringView(), &copy);
}

Result<void> EditorPackageSet::CheckUnloadedBulk(const EditorPackageInfo& info,
                                                 AssetDiagnostic& diagnostic) const noexcept {
    if (info.unsaved || info.store == nullptr) {
        return Result<void>::Success();
    }

    const usize unloaded = info.store->UnloadedCount();
    if (unloaded == 0) {
        return Result<void>::Success();
    }

    String original(*allocator_);
    auto checked = ProbeFile(info, original);
    if (!checked) {
        diagnostic = editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                             checked.Error(), info.id);
        return Result<void>::Failure(checked.Error());
    }

    if (checked.Value() == EditorFileCheck::Same) {
        return Result<void>::Success();
    }

    diagnostic = editor_package_detail::EditorDiagnostic(
        AssetDiagnosticCode::LostBulk, ErrorCode::StaleHandle, info.id,
        static_cast<uint32>(PackageSectionKind::Bulk));
    diagnostic.detail = unloaded;
    return Result<void>::Failure(ErrorCode::StaleHandle);
}

} // namespace rocks
