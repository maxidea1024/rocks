#pragma once

#include "AssetImportCompanionPath.h"
#include "AssetImportFailure.h"
#include "AssetImportLoadedSource.h"
#include "AssetImportLog.h"
#include "AssetImportOpenWriteGate.h"
#include "AssetImportOutputs.h"
#include "AssetImportProgressReport.h"
#include "EditorPackageReferences.h"

#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>

namespace rocks {

namespace asset_database_detail {

// 서비스가 임포터에 주는 문맥이다: 새 출력은 저장하지 않은 새 패키지, 재임포트는 기존 출력을
// 미리 등록해 같은 key 요청에 그 대표 에셋을 준다(타입 정확 일치 — 7.1절 18 A2f2).
class ImportContext final : public AssetImportContext {
public:
    ImportContext(Allocator& allocator, EditorPackageSet& set, TypeRegistry& types,
                  const AssetIndex& index, const AssetAliasTable& aliases, StringView path,
                  const AssetImporterInfo& info, Span<const AssetImportSource> sources,
                  const void* options, AssetId mainId, Array<EditorWarning>* warnings,
                  bool reimport, Span<const ImportTag> previousTags) noexcept
        : allocator_(allocator), set_(set), types_(types), index_(index), aliases_(aliases),
          path_(path), info_(info), sources_(sources), options_(options), mainId_(mainId),
          warnings_(warnings), reimport_(reimport), previousTags_(previousTags),
          access_(set.Access()), held_(allocator), outputs_(allocator), companions_(allocator),
          tags_(allocator), edited_(allocator) {
    }

    // 기존 출력 하나를 등록한다(아직 청하지 않음 — 재임포트의 기록·고아 출력, 또는 묶음이 미리
    // 만든 새 주 출력(created — 실패하면 버리고 저장은 새 파일 무리다)). 오류: 할당 실패.
    Result<void> AddExisting(StringView key, StringView path, AssetId id, TypeId type,
                             ObjectHandle asset, bool created) noexcept {
        MadeOutput made(allocator_);
        Result<void> step = made.key.TryAssign(key);
        if (step) {
            step = made.path.TryAssign(path);
        }

        if (step) {
            made.id = id;
            made.type = type;
            made.asset = asset;
            made.created = created;
            made.used = false;
            step = outputs_.TryPushBack(rocks::Move(made));
        }

        return step;
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return sources_;
    }

    const void* Options() const noexcept override {
        return options_;
    }

    bool IsReimport() const noexcept override {
        return reimport_;
    }

    ObjectRegistry& Registry() noexcept override {
        return set_.Registry();
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView key, TypeId type) noexcept override {
        using Out = Result<ObjectHandle>;
        auto invalid = [&](AssetDiagnosticCode code, ErrorCode error,
                           AssetId related = {}) noexcept {
            failure_ = AssetDiagnostic{};
            failure_.code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
            failure_.error = error;
            failure_.asset = mainId_;
            failure_.related = related;
            return Out::Failure(error);
        };
        const bool main = key.IsEmpty();
        if ((main && type != info_.outputType) || (!main && !IsOutputKey(key))) {
            return invalid(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        // 같은 key: 청하지 않은 기존 출력이면 그것(타입 정확 일치), 이미 청했으면 두 번째 요청.
        for (MadeOutput& made : outputs_) {
            if (made.key.View() != key) {
                continue;
            }

            if (made.used) {
                return invalid(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
            }

            if (made.type != type) {
                return invalid(AssetDiagnosticCode::TypeMismatch, ErrorCode::InvalidArgument,
                               made.id);
            }

            if (gate_ != nullptr && !made.created) {
                if (auto allowed = gate_->OnBeforeWrite(made.id, made.asset); !allowed) {
                    failure_ = gate_->LastFailure();
                    return Out::Failure(allowed.Error());
                }
            }

            made.used = true;
            return Out::Success(made.asset);
        }

        if (outputs_.Size() >= MaxImporterOutputs) {
            return invalid(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        if (auto creatable = CheckNewAssetType(type); !creatable) {
            return invalid(AssetDiagnosticCode::TypeMismatch, creatable.Error());
        }

        MadeOutput made(allocator_);
        Result<void> step = made.key.TryAssign(key);
        if (step) {
            step = made.path.TryAssign(path_);
        }

        if (step && !main) {
            step = made.path.TryAppend("_");
            if (step) {
                step = made.path.TryAppend(key);
            }
        }

        if (!step) {
            return invalid(AssetDiagnosticCode::None, step.Error());
        }

        auto parsed = ParseLogicalPath(allocator_, made.path.View());
        if (!parsed) {
            return invalid(parsed.Error() == ErrorCode::InvalidArgument
                               ? AssetDiagnosticCode::InvalidPath
                               : AssetDiagnosticCode::None,
                           parsed.Error());
        }

        // 별칭이 있는 경로는 점유된 것이다(New와 같다).
        if (const usize alias = aliases_.Find(parsed.Value().Key()); alias != AssetAliasNone) {
            return invalid(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists,
                           aliases_.At(alias).asset);
        }

        made.id = mainId_;
        if (!main) {
            // 지정 id(7.1절 22 A2g — 판정이 이미 점유를 봤다), 없으면 새 id.
            AssetId chosen{};
            for (const AssetImportOutputId& requested : requested_) {
                chosen = requested.key == key ? requested.id : chosen;
            }

            if (chosen.IsNull()) {
                auto fresh = AssetId::TryNew();
                if (!fresh) {
                    return invalid(AssetDiagnosticCode::None, fresh.Error());
                }

                chosen = fresh.Value();
            }

            made.id = chosen;
        }

        if (auto reserved = outputs_.TryReserve(outputs_.Size() + 1); !reserved) {
            return invalid(AssetDiagnosticCode::None, reserved.Error());
        }

        AssetDiagnostic diagnostic;
        auto created = set_.Create(parsed.Value(), type, made.id, &diagnostic);
        if (!created) {
            failure_ = diagnostic;
            return Out::Failure(created.Error());
        }

        // Create는 패키지를 준다 — 임포터에는 그 대표 에셋(이름 빈 자식)을 준다. 방금 만든 패키지라
        // 대표 에셋이 있다.
        auto representative = set_.Registry().FindChild(access_, created.Value(), "");
        made.type = type;
        made.asset = representative.Value();
        (void)outputs_.TryPushBack(rocks::Move(made));
        return Out::Success(representative.Value());
    }

    Result<ObjectHandle> CreateCompanion(StringView suffix, TypeId type,
                                         AssetImportCompanionName naming) noexcept override {
        using Out = Result<ObjectHandle>;
        const auto refuse = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
            failure_ = AssetDiagnostic{};
            failure_.code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
            failure_.error = error;
            failure_.asset = mainId_;
            return Out::Failure(error);
        };
        bool hasMain = false;
        for (const MadeOutput& made : outputs_) {
            hasMain = hasMain || (made.key.IsEmpty() && made.used);
        }

        if (reimport_ || !hasMain || !IsOutputKey(suffix) || pathCheck_.isFree == nullptr ||
            companions_.Size() >= MaxImporterCompanions) {
            return refuse(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        if (auto creatable = CheckNewAssetType(type); !creatable) {
            return refuse(AssetDiagnosticCode::TypeMismatch, creatable.Error());
        }

        AssetDiagnostic diagnostic;
        auto found = FindCompanionPath(allocator_, path_,
                                       {.suffix = suffix,
                                        .unique = naming == AssetImportCompanionName::Unique,
                                        .check = pathCheck_,
                                        .reservedKeys = reservedKeys_},
                                       diagnostic);
        if (!found) {
            return refuse(diagnostic.code, found.Error());
        }

        if (!found.Value()) {
            return Out::Success(ObjectHandle{});
        }

        MadeCompanion made(allocator_);
        const LogicalPath& path = found.Value().Value();
        auto id = AssetId::TryNew();
        Result<void> step = id ? made.suffix.TryAssign(suffix) : Result<void>::Failure(id.Error());
        if (step) {
            step = made.path.TryAssign(path.Text());
        }

        // 만든 뒤에 적을 자리가 없는 일이 없게 먼저 잡는다.
        if (step) {
            step = companions_.TryEnsureCapacity(companions_.Size() + 1);
        }

        if (!step) {
            return refuse(AssetDiagnosticCode::None, step.Error());
        }

        made.id = id.Value();
        auto created = set_.Create(path, type, made.id, &diagnostic);
        if (!created) {
            failure_ = diagnostic;
            return Out::Failure(created.Error());
        }

        // 방금 만든 패키지라 대표 에셋이 있다.
        const ObjectHandle representative =
            set_.Registry().FindChild(access_, created.Value(), "").Value();
        (void)companions_.TryPushBack(rocks::Move(made));
        return Out::Success(representative);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle output, Array<uint8>&& raw) noexcept override {
        for (MadeOutput& made : outputs_) {
            if (made.asset != output) {
                continue;
            }

            // 다 만들고 나서 저장이 실패하지 않도록 지금 거부한다.
            const uint64 bytes = raw.Size();
            if (bytes > bulkLimit_ - made.addedBytes) {
                Log::Error(LogAssetImport,
                           "The data of '{Path}' is larger than one package file can hold "
                           "({Limit} bytes)",
                           made.path.View(), bulkLimit_);
                return Result<BulkDataRef>::Failure(ErrorCode::CapacityExceeded);
            }

            if (auto reserved = made.added.TryReserve(made.added.Size() + 1); !reserved) {
                return Result<BulkDataRef>::Failure(reserved.Error());
            }

            auto added = set_.Find(made.id)->store->AddUnsaved(rocks::Move(raw));
            if (added) {
                made.addedBytes += bytes;
                (void)made.added.TryPushBack(added.Value());
            }

            return added;
        }

        return Result<BulkDataRef>::Failure(ErrorCode::InvalidArgument);
    }

    // 이번에 더한 bulk를 버린다. 닫지 않는 패키지(열린 채 재임포트)에 읽을 곳 없는 큰 자료가 남지
    // 않게 한다.
    void DropAddedBulks() noexcept {
        for (MadeOutput& made : outputs_) {
            for (const BulkDataRef& bulk : made.added) {
                (void)set_.UnstageBulk(made.id, bulk);
            }

            made.added.Clear();
        }
    }

    Result<Span<const uint8>> ReadSource(usize index) noexcept override {
        using Out = Result<Span<const uint8>>;
        if (!info_.readsSourcesOnDemand || index >= loaded_.Size()) {
            return AssetImportContext::ReadSource(index);
        }

        // 앞의 원본을 먼저 놓는다(둘을 함께 쥐지 않는다).
        LoadedSource& source = loaded_[index];
        held_ = Array<uint8>(allocator_);
        ContentHash digest{};
        AssetDiagnostic diagnostic;
        if (auto read = ReadImportSource(*files_, source.path.View(), held_, digest,
                                         info_.maxSourceBytes, &diagnostic);
            !read) {
            failure_ = diagnostic;
            failure_.asset = mainId_;
            failure_.detail = index;
            return Out::Failure(read.Error());
        }

        if (source.wasRead && digest != source.digest) {
            Log::Error(LogAssetImport, "'{Source}' changed while it was imported",
                       source.path.View());
            held_ = Array<uint8>(allocator_);
            (void)Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::Busy, index);
            return Out::Failure(ErrorCode::Busy);
        }

        source.digest = digest;
        source.size = held_.Size();
        source.wasRead = true;
        return Out::Success(held_.View());
    }

    Result<void> ReportProgress(uint64 done, uint64 total) noexcept override {
        return progress_ != nullptr ? progress_->Report(done, total)
                                    : AssetImportContext::ReportProgress(done, total);
    }

    bool IsExistingOutput(ObjectHandle output) const noexcept override {
        for (const MadeOutput& made : outputs_) {
            if (made.asset == output) {
                return !made.created;
            }
        }

        return false;
    }

    Result<PackageBulkSource*> OutputBulk(ObjectHandle output) noexcept override {
        for (const MadeOutput& made : outputs_) {
            if (made.asset == output) {
                return Result<PackageBulkSource*>::Success(set_.Find(made.id)->store);
            }
        }

        return Result<PackageBulkSource*>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        if (!AssetDiagnosticIsWarning(code)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (warnings_ == nullptr) {
            return Result<void>::Success();
        }

        EditorWarning warning;
        warning.kind = EditorWarningKind::ImportWarning;
        warning.diagnostic.code = code;
        warning.diagnostic.asset = mainId_;
        warning.diagnostic.detail = detail;
        return warnings_->TryPushBack(warning);
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override {
        failure_ = AssetDiagnostic{};
        failure_.code = code;
        failure_.error = error;
        failure_.asset = mainId_;
        failure_.detail = detail;
        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView key, StringView value) noexcept override {
        const StringView prefix = info_.tagPrefix.IsEmpty() ? info_.name : info_.tagPrefix;
        if (!IsValidImportTag(prefix, key, value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const ImportTag& tag : tags_) {
            if (tag.key.View() == key && tag.value.View() == value) {
                return Result<void>::Success();
            }
        }

        if (tags_.Size() >= MaxImportTags) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ImportTag tag(allocator_);
        Result<void> step = tag.key.TryAssign(key);
        if (step) {
            step = tag.value.TryAssign(value);
        }

        if (!step) {
            return step;
        }

        return tags_.TryPushBack(rocks::Move(tag));
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return previousTags_;
    }

    Result<ObjectHandle> OpenAsset(AssetId asset) noexcept override {
        using Out = Result<ObjectHandle>;
        auto refuse = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
            failure_ = AssetDiagnostic{};
            failure_.code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
            failure_.error = error;
            failure_.asset = mainId_;
            failure_.related = asset;
            return Out::Failure(error);
        };
        // 자기 출력은 Output으로 받는다.
        bool own = asset.IsNull() || asset == mainId_;
        for (const MadeOutput& made : outputs_) {
            own = own || made.id == asset;
        }

        if (own) {
            return refuse(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        // 묶음 구성원 주 출력(A2f3d)을 먼저 본다 — 새 구성원은 색인에 없다.
        for (const ImportGroupMember& member : members_) {
            if (member.id == asset) {
                return Out::Success(member.asset);
            }
        }

        // 열린 채 재임포트는 저장하지 않은 새 패키지도 받는다(색인에 없다).
        if (gate_ == nullptr || set_.Find(asset) == nullptr) {
            auto found = index_.FindById(asset);
            if (!found) {
                return refuse(found.Error() == ErrorCode::NotFound
                                  ? AssetDiagnosticCode::MissingDependency
                                  : AssetDiagnosticCode::DuplicateAssetId,
                              found.Error());
            }
        }

        AssetDiagnostic diagnostic;
        auto opened = set_.Open(asset, warnings_, &diagnostic);
        if (!opened) {
            failure_ = diagnostic;
            return Out::Failure(opened.Error());
        }

        // Open은 패키지를 준다 — 대표 에셋(이름 빈 자식 — 패키지에 늘 있다)을 준다.
        auto representative = set_.Registry().FindChild(access_, opened.Value(), "");
        return representative ? Out::Success(representative.Value())
                              : refuse(AssetDiagnosticCode::None, representative.Error());
    }

    Result<ObjectHandle> EditAsset(AssetId asset) noexcept override {
        using Out = Result<ObjectHandle>;
        auto refuse = [&](AssetDiagnosticCode code, ErrorCode error, AssetId related) noexcept {
            failure_ = AssetDiagnostic{};
            failure_.code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
            failure_.error = error;
            failure_.asset = mainId_;
            failure_.related = related;
            return Out::Failure(error);
        };
        // 자기 출력과 묶음 구성원의 출력(주 출력·재임포트 기록 출력)은 고치지 않는다(구성원은 자기
        // 임포터가 만들고 그 출력 단계에서 저장한다).
        bool own = asset.IsNull() || asset == mainId_;
        for (const MadeOutput& made : outputs_) {
            own = own || made.id == asset;
        }

        for (AssetId owned : groupOwned_) {
            own = own || owned == asset;
        }

        for (const ImportGroupMember& member : members_) {
            own = own || member.id == asset;
        }

        if (own) {
            return refuse(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, asset);
        }

        for (const EditedAsset& edited : edited_) {
            if (edited.id == asset) {
                return Out::Success(edited.asset);
            }
        }

        if (edited_.Size() >= MaxImportEditedAssets) {
            return refuse(AssetDiagnosticCode::None, ErrorCode::CapacityExceeded, asset);
        }

        // 열린 채 재임포트는 색인에 없는 열린 패키지(저장하지 않은 새 것, 파일이 사라졌다고 표시한
        // 것)도 받는다. 그 밖에는 열려 있어도 색인을 본다(같은 id 둘을 쓰기 전에 거부한다).
        const EditorPackageInfo* openInfo = set_.Find(asset);
        const bool unindexed =
            gate_ != nullptr && openInfo != nullptr && (openInfo->unsaved || openInfo->missing);
        if (!unindexed) {
            auto found = index_.FindById(asset);
            if (!found) {
                return refuse(found.Error() == ErrorCode::NotFound
                                  ? AssetDiagnosticCode::MissingDependency
                                  : AssetDiagnosticCode::DuplicateAssetId,
                              found.Error(), asset);
            }
        }

        // 전부터 열려 있고 저장하지 않은 편집이 있으면 그 편집까지 저장하게 되므로 Busy다(전파
        // 대상·재임포트 구성원과 같은 규칙 — 저장하지 않는 열린 채 재임포트에는 없다).
        const bool wasOpen = WasOpenBefore(before_, asset);
        if (gate_ == nullptr && wasOpen && openInfo != nullptr && openInfo->dirty) {
            return refuse(AssetDiagnosticCode::None, ErrorCode::Busy, asset);
        }

        if (auto reserved = edited_.TryReserve(edited_.Size() + 1); !reserved) {
            return refuse(AssetDiagnosticCode::None, reserved.Error(), asset);
        }

        AssetDiagnostic diagnostic;
        auto opened = set_.Open(asset, warnings_, &diagnostic);
        if (!opened) {
            // 열기 진단의 코드·세부는 두고 asset·related를 문맥 규칙(주 출력·대상)으로 맞춘다.
            failure_ = diagnostic;
            failure_.error = opened.Error();
            failure_.asset = mainId_;
            failure_.related = asset;
            return Out::Failure(opened.Error());
        }

        // 저장할 수 없는 대상은 지금 거부한다(Save와 같은 진단 — 출력을 저장하기 전에).
        const EditorPackageInfo* info = set_.Find(asset);
        if (info != nullptr && info->readOnly) {
            return refuse(AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported, asset);
        }

        if (info != nullptr && info->writeProtected) {
            return refuse(AssetDiagnosticCode::None, ErrorCode::PermissionDenied, asset);
        }

        if (info != nullptr) {
            AssetDiagnostic lost;
            if (auto checked = editor_package_detail::CheckReferences(allocator_, set_.Registry(),
                                                                      access_, *info, {}, lost);
                !checked) {
                return refuse(lost.code, lost.error, lost.related.IsNull() ? asset : lost.related);
            }
        }

        auto representative = set_.Registry().FindChild(access_, opened.Value(), "");
        if (!representative) {
            return refuse(AssetDiagnosticCode::None, representative.Error(), asset);
        }

        if (gate_ != nullptr) {
            if (auto allowed = gate_->OnBeforeWrite(asset, representative.Value()); !allowed) {
                failure_ = gate_->LastFailure();
                failure_.asset = mainId_;
                failure_.related = asset;
                return Out::Failure(allowed.Error());
            }
        }

        (void)edited_.TryPushBack(EditedAsset{asset, representative.Value(), wasOpen});
        return Out::Success(representative.Value());
    }

    usize GroupSize() const noexcept override {
        return members_.Size();
    }

    usize GroupIndex() const noexcept override {
        return groupIndex_;
    }

    AssetId MemberAsset(usize index) const noexcept override {
        return index < members_.Size() ? members_[index].id : AssetId{};
    }

    // 하나씩 읽을 원본과 출력 하나의 bulk 합 상한이다(7.1절 28 A2m).
    void SetSourceFiles(platform::FileSystem& files, Span<LoadedSource> loaded,
                        uint64 bulkLimit) noexcept {
        files_ = &files;
        loaded_ = loaded;
        bulkLimit_ = bulkLimit;
    }

    // 임포터 호출 동안의 진행 보고다(null이면 끝났다). 끝나면 쥔 원본도 놓는다.
    void SetProgress(ImportProgressReport* progress) noexcept {
        progress_ = progress;
        if (progress == nullptr) {
            held_ = Array<uint8>(allocator_);
        }
    }

    // 묶음 구성원 주 출력 표와 이 구성원 번호다(A2f3d — 단일 임포트는 자기 하나).
    void SetGroup(Span<const ImportGroupMember> members, usize index) noexcept {
        members_ = members;
        groupIndex_ = index;
    }

    // 열린 채 재임포트의 쓰기 문이다(null이면 보통 임포트 — MeshEditor 10.10절 3).
    void SetWriteGate(OpenWriteGate* gate) noexcept {
        gate_ = gate;
    }

    // 묶음 전에 열려 있던 패키지 id(id 순)다(EditAsset의 Busy 판정 — 7.1절 20 A2f4).
    void SetOpenBefore(Span<const AssetId> before) noexcept {
        before_ = before;
    }

    // 묶음 구성원의 출력 id(주 출력·재임포트 기록 출력)다(EditAsset이 거부한다).
    void SetGroupOwned(Span<const AssetId> owned) noexcept {
        groupOwned_ = owned;
    }

    // 추가 출력 키의 지정 id다(7.1절 22 A2g — 호출 동안 산다).
    void SetRequestedOutputs(Span<const AssetImportOutputId> requested) noexcept {
        requested_ = requested;
    }

    // 독립 에셋의 경로를 볼 함수와 피할 경로 키다(임포터 호출 동안 산다). 없으면 만들 수 없다.
    void SetCompanionPaths(const NewPathCheck& check, Span<const StringView> reserved) noexcept {
        pathCheck_ = check;
        reservedKeys_ = reserved;
    }

    // 이번에 만든 독립 에셋(만든 순서)이다.
    Span<const MadeCompanion> Companions() const noexcept {
        return companions_.View();
    }

    // EditAsset으로 연 다른 에셋(부른 순서, id마다 하나)이다.
    Span<const EditedAsset> Edited() const noexcept {
        return edited_.View();
    }

    Span<const MadeOutput> Outputs() const noexcept {
        return outputs_.View();
    }

    // 이번에 더한 임포터 태그다(더한 순서 — 기록 쓰기가 정렬한다).
    Span<const ImportTag> Tags() const noexcept {
        return tags_.View();
    }

    // 마지막 실패 진단이다(Output·Fail이 남긴 것 — 없으면 code None).
    const AssetDiagnostic& LastFailure() const noexcept {
        return failure_;
    }

private:
    // 새 패키지로 만들 수 있는 타입(추상 아닌 에셋 클래스)인지다. 오류: 모르는 타입 NotFound,
    // 그렇지 않으면 InvalidArgument, 타입 조회 오류.
    Result<void> CheckNewAssetType(TypeId type) const noexcept {
        auto lease = types_.Acquire(type);
        if (!lease) {
            return Result<void>::Failure(lease.Error() != ErrorCode::TypeMismatch
                                             ? lease.Error()
                                             : ErrorCode::InvalidArgument);
        }

        const bool creatable = lease.Value().IsA(GeneratedType<Asset>::Id()) &&
                               !HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract);
        return creatable ? Result<void>::Success()
                         : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator_;
    EditorPackageSet& set_;
    TypeRegistry& types_;
    const AssetIndex& index_;
    const AssetAliasTable& aliases_;
    StringView path_;
    const AssetImporterInfo& info_;
    Span<const AssetImportSource> sources_;
    const void* options_;
    AssetId mainId_;
    Array<EditorWarning>* warnings_;
    bool reimport_;
    Span<const ImportTag> previousTags_;
    Span<const ImportGroupMember> members_{};
    usize groupIndex_ = 0;
    Span<const AssetId> before_{};
    Span<const AssetId> groupOwned_{};
    Span<const AssetImportOutputId> requested_{};
    OpenWriteGate* gate_ = nullptr;
    platform::FileSystem* files_ = nullptr;
    Span<LoadedSource> loaded_{};
    uint64 bulkLimit_ = 0;
    ImportProgressReport* progress_ = nullptr;
    ObjectAccessContext access_;
    // ReadSource가 마지막으로 읽은 원본이다.
    Array<uint8> held_;
    Array<MadeOutput> outputs_;
    Array<MadeCompanion> companions_;
    NewPathCheck pathCheck_;
    Span<const StringView> reservedKeys_{};
    Array<ImportTag> tags_;
    Array<EditedAsset> edited_;
    AssetDiagnostic failure_;
};

} // namespace asset_database_detail

} // namespace rocks
