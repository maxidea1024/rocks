#include "AssetDatabaseInternal.h"
#include "AssetImportInspect.h"
#include "AssetImportLog.h"
#include "AssetImportRoles.h"

#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Object/PropertyPath.h>
#include <Progress/ProgressCounter.h>
#include <Progress/ProgressScope.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextJson.h>
#include <Serialization/Record.h>

// 새 임포트·재임포트·묶음 임포트다(Docs/Design/AssetSystem 7.1절 18 A2f1b·A2f2a, 7.1절 19 A2f3d).
namespace rocks {

namespace {

using asset_database_detail::FixedRoleOf;
using asset_database_detail::ImportRoleOrder;
using asset_database_detail::OrderImportRoles;
using reflection_text::AssignmentTarget;
using reflection_text::TextAssignment;
using reflection_text::TextCodecOptions;
using reflection_text::TextDiagnostics;

// 옵션 Record(schema = 옵션 struct id, version = 그 버전)의 필드다: 옵션 값의 정규 JSON 텍스트
// (리플렉션 JSON 표기 — 재임포트는 기본값 struct에 다시 대입한다, 7.1절 18).
constexpr Guid ImportOptionsTextField{0, 1};
// 옵션 JSON 텍스트의 처음 용량이다(StringBuilder가 늘린다).
constexpr usize OptionsJsonBytes = 512;

template <class T>
Result<T> FailImport(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                     AssetId asset = {}, uint64 detail = 0) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
        failure->detail = detail;
    }

    return Result<T>::Failure(error);
}

// 지정 id 점유 실패다(7.1절 22 A2g — related = 그 id).
template <class T>
Result<T> FailTakenId(AssetDiagnostic* failure, AssetId id, AssetId asset = {}) noexcept {
    auto failed = FailImport<T>(failure, AssetDiagnosticCode::DuplicateAssetId,
                                ErrorCode::AlreadyExists, asset);
    if (failure != nullptr) {
        failure->related = id;
    }

    return failed;
}

// 옵션 struct 값 하나다(타입 lease의 함수표로 만들고 소멸한다 — lease는 임포터 표가 쥔다).
class OptionsValue {
public:
    explicit OptionsValue(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    OptionsValue(const OptionsValue&) = delete;
    OptionsValue& operator=(const OptionsValue&) = delete;

    ~OptionsValue() {
        if (memory_ != nullptr) {
            lease_->StructOps().destroy(memory_);
            (void)allocator_->Deallocate(memory_);
        }
    }

    Result<void> Make(const TypeLease& lease) noexcept {
        const RuntimeStructOps& ops = lease.StructOps();
        auto memory = allocator_->Allocate(ops.size, ops.alignment);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        if (auto made = ::rocks::detail::ConstructValue(ops, memory.Value(), *allocator_); !made) {
            static_cast<void>(allocator_->Deallocate(memory.Value()));
            return made;
        }

        lease_ = &lease;
        memory_ = memory.Value();
        return Result<void>::Success();
    }

    void* Get() const noexcept {
        return memory_;
    }

    const TypeLease& Lease() const noexcept {
        return *lease_;
    }

private:
    Allocator* allocator_;
    const TypeLease* lease_ = nullptr;
    void* memory_ = nullptr;
};

// 대입 경로의 첫 이름이다(`.`·`[` 앞).
StringView FirstName(StringView path) noexcept {
    for (usize index = 0; index < path.ByteCount(); ++index) {
        const char c = path.Data()[index];
        if (c == '.' || c == '[') {
            return path.SliceBytes(0, index);
        }
    }

    return path;
}

// 출력 key 규칙이다(ImportRecord outputKey — 1–MaxImportOutputKeyBytes byte의 `[A-Za-z0-9_]`).
bool IsOutputKey(StringView key) noexcept {
    if (key.IsEmpty() || key.ByteCount() > MaxImportOutputKeyBytes) {
        return false;
    }

    for (usize index = 0; index < key.ByteCount(); ++index) {
        const char c = key.Data()[index];
        const bool word =
            (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!word) {
            return false;
        }
    }

    return true;
}

// 읽은 원본 하나다.
struct LoadedSource {
    explicit LoadedSource(Allocator& allocator) noexcept
        : role(allocator), path(allocator), location(allocator), bytes(allocator) {
    }

    LoadedSource(LoadedSource&&) noexcept = default;
    LoadedSource& operator=(LoadedSource&&) noexcept = default;

    String role;
    String path;
    AssetSourceLocation location;
    Array<uint8> bytes;
    ContentHash digest{};
    // 원본의 byte 수다(하나씩 읽는 임포터에서는 bytes를 쥐지 않는다).
    uint64 size = 0;
    int32 number = NoImportSourceNumber;
    // digest·size를 정했는지다(읽은 적이 있다).
    bool wasRead = false;
};

// 임포터 실행 하나의 진행 보고다(7.1절 28 A2m 3항). 임포터가 안에서 여는 구간은 이 구간을 채운다.
// 스택 객체다(ProgressScope 계약).
class ImportProgressReport {
public:
    ImportProgressReport() noexcept : scope_(1.0) {
        scope_.EnterStep(1.0);
    }

    Result<void> Report(uint64 done, uint64 total) noexcept {
        if (done > total || done < done_ || (started_ && total != total_)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!started_) {
            started_ = true;
            total_ = total;
            if (auto made = scope_.MakeCounter(total)) {
                counter_ = rocks::Move(made.Value());
            } else {
                Log::Warning(LogAssetImport,
                             "The import progress could not be counted ({Error}); the import runs "
                             "without it",
                             ErrorCodeName(made.Error()));
            }
        }

        if (done > done_) {
            counter_.Add(done - done_);
            done_ = done;
        }

        return scope_.CheckCancelled();
    }

private:
    ProgressScope scope_;
    // scope_보다 먼저 놓는다.
    ProgressCounter counter_;
    uint64 total_ = 0;
    uint64 done_ = 0;
    bool started_ = false;
};

// 만든 출력 하나다.
struct MadeOutput {
    explicit MadeOutput(Allocator& allocator) noexcept
        : key(allocator), path(allocator), added(allocator) {
    }

    MadeOutput(MadeOutput&&) noexcept = default;
    MadeOutput& operator=(MadeOutput&&) noexcept = default;

    String key;
    String path;
    AssetId id{};
    TypeId type{};
    ObjectHandle asset{};
    // 이번에 더한 bulk raw의 합이다(패키지 파일 상한 — AddBulk).
    uint64 addedBytes = 0;
    // 이번에 더한 bulk다(열린 채 재임포트가 실패하면 되돌린다 — DropAddedBulks).
    Array<BulkDataRef> added;
    // 이번에 만든 패키지인지(거짓이면 재임포트의 기존 출력 — 실패해도 지우지 않는다)와 임포터가
    // 이번에 청했는지다(청하지 않은 기존 출력은 고아 경고).
    bool created = true;
    bool used = true;
};

// EditAsset으로 연 다른 에셋 하나다(7.1절 20 A2f4). wasOpen은 이번 실행 전부터 열려
// 있었는지다(실패하면 메모리 값이 디스크와 달라지므로 dirty로 둔다).
struct EditedAsset {
    AssetId id{};
    ObjectHandle asset{};
    bool wasOpen = false;
};

// before(id 순)에 id가 있는지다.
bool WasOpenBefore(Span<const AssetId> before, AssetId id) noexcept {
    const usize at = algo::LowerBound(before, id, [](AssetId left, AssetId key) noexcept {
        return GuidLess(left.value, key.value);
    });
    return at < before.Size() && before[at] == id;
}

using asset_database_detail::ImportGroupMember;

// 열린 채 재임포트가 이미 있던 객체를 쓰기 직전에 지나는 문이다(MeshEditor 10.10절 3): 저장할 수
// 있는 패키지인지 보고 observer에 알린다. 객체마다 한 번이다.
class OpenWriteGate final : public AssetReimportObserver {
public:
    OpenWriteGate(Allocator& allocator, const EditorPackageSet& set,
                  AssetReimportObserver& observer) noexcept
        : set_(set), observer_(observer), announced_(allocator) {
    }

    Result<void> OnBeforeWrite(AssetId package, ObjectHandle object) noexcept override {
        failure_ = AssetDiagnostic{};
        failure_.asset = package;
        for (AssetId one : announced_) {
            if (one == package) {
                return Result<void>::Success();
            }
        }

        Result<void> step = announced_.TryReserve(announced_.Size() + 1);
        if (step) {
            step = set_.CheckWritable(package, &failure_);
        }

        if (step) {
            step = observer_.OnBeforeWrite(package, object);
        }

        if (!step) {
            failure_.error = step.Error();
            if (!refused_) {
                refused_ = true;
                refusal_ = failure_;
            }

            return step;
        }

        (void)announced_.TryPushBack(package);
        return Result<void>::Success();
    }

    // 마지막 실패의 진단이다(asset = 거부된 패키지).
    const AssetDiagnostic& LastFailure() const noexcept {
        return failure_;
    }

    // 처음 거부의 진단이다(거부한 적이 없으면 null). 임포터나 hook이 거부를 삼키고 성공을 돌려줘도
    // 재임포트는 이것으로 실패한다.
    const AssetDiagnostic* Refusal() const noexcept {
        return refused_ ? &refusal_ : nullptr;
    }

private:
    const EditorPackageSet& set_;
    AssetReimportObserver& observer_;
    Array<AssetId> announced_;
    AssetDiagnostic failure_;
    AssetDiagnostic refusal_;
    bool refused_ = false;
};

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
          access_(set.Access()), held_(allocator), outputs_(allocator), tags_(allocator),
          edited_(allocator) {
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

        auto lease = types_.Acquire(type);
        if (!lease || !lease.Value().IsA(GeneratedType<Asset>::Id()) ||
            HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract)) {
            return invalid(AssetDiagnosticCode::TypeMismatch,
                           !lease && lease.Error() != ErrorCode::TypeMismatch
                               ? lease.Error()
                               : ErrorCode::InvalidArgument);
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

        if (info != nullptr && !info->unresolved.IsEmpty()) {
            return refuse(AssetDiagnosticCode::MissingDependency, ErrorCode::InvalidArgument,
                          info->unresolved[0].target);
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
    Array<ImportTag> tags_;
    Array<EditedAsset> edited_;
    AssetDiagnostic failure_;
};

// 기록 옵션 Record(schema = 옵션 struct, 버전 ≤ 지금 버전, 필드 1 = JSON)를 target에 대입한다.
// 오류: schema·버전·형식 위반(Record 판정의 오류 — 호출자는 InvalidImportOption), JSON 문법
// InvalidArgument, 대입 진단 InvalidArgument(diagnostics), 할당 실패.
Result<void> ApplyRecordedOptions(Allocator& allocator, const AssignmentTarget& target,
                                  const TypeLease& lease, Span<const uint8> record,
                                  const TextCodecOptions& codec,
                                  TextDiagnostics& diagnostics) noexcept {
    auto reader = RecordReader::Open(allocator, record, lease.Id(), 1, lease.Schema().version);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    // 필드 1이 없거나(NotFound) wire가 String이 아니면 형식 위반이다(InvalidArgument).
    auto field = reader.Value().Find(ImportOptionsTextField);
    if (!field && field.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(field.Error());
    }

    if (!field || field.Value().wireType != static_cast<uint32>(WireType::String)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    JsonDocument document(allocator);
    const Span<const uint8> payload = field.Value().payload;
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(payload.Data()), payload.Size()));
    if (!parsed.Succeeded()) {
        return Result<void>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::InvalidArgument);
    }

    auto prepared = reflection_text::ImportJson(document.Root(), target, codec, diagnostics);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    auto published = prepared.Value().Publish();
    return published ? Result<void>::Success() : Result<void>::Failure(published.Error());
}

} // namespace

// 묶음 구성원 하나의 실행 상태다(7.1절 19 A2f3d — 단일 Import·Reimport는 구성원 하나짜리 묶음):
// 판정(PrepareImport·PrepareReimport)이 경로·임포터·원본·기존 출력을 채우고, 주 출력 단계가 새
// 주 출력을 만들고, StageImport가 원본을 읽어 임포터를 부르고 결과·기록 입력을 만들며, 저장
// 단계가 무리별로 저장한다. 문맥이 이 상태의 칸을 가리키므로 옮기지 않는다(UniquePtr로 둔다).
struct AssetService::ImportRun {
    // 기존 출력 하나(주 출력은 빈 key)다: 재임포트의 기록·고아 출력, 또는 주 출력 단계가 미리
    // 만든 새 주 출력(created).
    struct Existing {
        explicit Existing(Allocator& allocator) noexcept : key(allocator), path(allocator) {
        }

        Existing(Existing&&) noexcept = default;
        Existing& operator=(Existing&&) noexcept = default;

        String key;
        String path;
        AssetId id{};
        TypeId type{};
        ObjectHandle asset{};
        bool created = false;
    };

    ImportRun(Allocator& allocator, const ProjectLayout& layout) noexcept
        : roots(allocator, layout), ordered(allocator), numbers(allocator), resolved(allocator),
          inspection(allocator), recorded(allocator), existing(allocator), read(allocator),
          contextSources(allocator), options(allocator), optionsRecord(allocator),
          pending(allocator), keptSources(allocator), recordSources(allocator),
          recordOutputs(allocator), recordTags(allocator), ownedRecord(allocator) {
    }

    ImportRun(const ImportRun&) = delete;
    ImportRun& operator=(const ImportRun&) = delete;

    // 입력(호출자 소유).
    const AssetImportGroupMember* member = nullptr;
    AssetImportResult* result = nullptr;
    // 판정이 채운다.
    Optional<LogicalPath> path;
    AssetId mainId{};
    AssetImporter* importer = nullptr;
    AssetSourceRoots roots;
    const AssetAliasTable* aliases = nullptr;
    // 원본(판정 순서 — 고정 역할 → 접두 역할)과 그 경로 문자열(재임포트가 기록에서 푼 것).
    Array<AssetImportSourceInput> ordered;
    // ordered와 짝인 파일 번호다(미리 보지 않는 임포터면 비었다).
    Array<int32> numbers;
    Array<String> resolved;
    // 미리 본 주 원본과 임포터의 답이다(InspectSources — ordered가 답의 역할 문자열을 가리킨다).
    // StageImport가 읽은 byte를 가져간다(하나씩 읽는 임포터가 미리 봤으면 비었다).
    Optional<LoadedSource> inspected;
    AssetImportInspection inspection;
    // 재임포트의 옛 소유 기록(옵션·태그를 임포터 실행이 끝날 때까지 가리킨다).
    ImportRecord recorded;
    Span<const uint8> recordedOptions{};
    Span<const ImportTag> previousTags{};
    Array<Existing> existing;
    // StageImport가 채운다.
    Array<LoadedSource> read;
    Array<AssetImportSource> contextSources;
    OptionsValue options;
    Array<uint8> optionsRecord;
    // 이번 구성원의 경고(절대 경로·임포터 경고·고아 출력 — 성공할 때만 넘긴다).
    Array<EditorWarning> pending;
    UniquePtr<ImportContext> context;
    // 열린 채 재임포트의 쓰기 문이다(RunImportGroup이 소유한다 — 없으면 보통 임포트).
    OpenWriteGate* gate = nullptr;
    // 문서가 여전히 가리키지만 지금 파일이 없는, 없어도 되는 기록 원본이다(recorded를 가리킨다).
    // 하나라도 있으면 이번에 만들지 않은 기록 출력도 기록에 남긴다.
    Array<const ImportSource*> keptSources;
    Array<ImportSourceInput> recordSources;
    Array<ImportOutputInput> recordOutputs;
    Array<ImportTagInput> recordTags;
    // 주 출력의 소유 기록 byte다(저장 전에 만든다 — 저장 사이에 할당이 실패하지 않게).
    Array<uint8> ownedRecord;
    // 주 출력까지 저장했는지다(기존 파일 교체 뒤의 실패에서 결과를 남긴다).
    bool mainSaved = false;
};

Result<void> AssetService::Import(const AssetDatabaseLock& lock, StringView path,
                                  Span<const AssetImportSourceInput> sources, StringView importer,
                                  Span<const TextAssignment> assignments,
                                  TextDiagnostics& diagnostics, AssetImportResult& result,
                                  Array<EditorWarning>* warnings, AssetDiagnostic* failure,
                                  const AssetImportIds& ids) noexcept {
    AssetImportGroupMember member;
    member.path = path;
    member.sources = sources;
    member.importer = importer;
    member.assignments = assignments;
    member.ids = ids;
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
    AssetDiagnostic* failure, bool replaceSources) noexcept {
    result.propagated.Clear();
    result.states.Clear();
    AssetImportGroupMember member;
    member.path = path;
    member.sources = overrides;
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
    // 둔다(이번 실행이 연 대상은 CloseOpened가 버린다). 이미 저장한 대상은 디스크와 같으므로 두지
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
        (void)set_.CloseOpened(before.View());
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
                } else if (step && info != nullptr && !info->unresolved.IsEmpty()) {
                    diagnostic = AssetDiagnostic{};
                    diagnostic.code = AssetDiagnosticCode::MissingDependency;
                    diagnostic.error = ErrorCode::InvalidArgument;
                    diagnostic.asset = referencer;
                    diagnostic.related = info->unresolved[0].target;
                    step = Result<void>::Failure(ErrorCode::InvalidArgument);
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

    // 저장 준비(저장 사이에 할당이 실패하지 않게): 되돌리기의 OS 경로 버퍼·새 파일 이름 표·색인
    // 갱신 이름 표.
    current = 0;
    usize outputCount = 0;
    usize pendingCount = 0;
    for (const UniquePtr<ImportRun>& run : runs) {
        outputCount += run->context->Outputs().Size();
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
        if (auto begun = engineWrite.Begin(one->path->GetMount()); !begun) {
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
        (void)set_.CloseOpened(before.View());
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
        for (usize mountIndex = 0; mountIndex < AssetMountCount; ++mountIndex) {
            const AssetMount mount = static_cast<AssetMount>(mountIndex);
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
        }

        if (failure != nullptr) {
            *failure = diagnostic;
        }

        return mark(diagnostic.error);
    };
    // 저장 직전마다 저장 경고(NotDurable·고아 임시 파일 — 새 패키지는 미해결 import가 없다)와
    // 되돌리기 경고(새 파일마다 하나)·구성원 경고 자리를 잡는다.
    constexpr usize SaveWarnings = 2;
    auto reserveWarnings = [&]() noexcept {
        return warnings == nullptr ? Result<void>::Success()
                                   : warnings->TryReserve(warnings->Size() + SaveWarnings +
                                                          savedFiles.Capacity() + pendingCount);
    };
    const EditorSaveOptions save{};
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
            saved = reserveWarnings();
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
            Result<void> saved = reserveWarnings();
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
    // 저장 순서(7.1절 19 A2f3d·20 A2f4): 새 비주 출력 → 새 주 출력 → 고친 다른 에셋 → 기존 비주
    // 출력 → 기존 주 출력(무리 안에서는 구성원 순서·Output 순서). 새 파일을 먼저 써서 교체한 기존
    // 파일이 없는 새 파일을 가리키는 일이 없게 하고, 고친 에셋(스켈레톤 본 등)은 그것에 기대는 기존
    // 출력보다 먼저, 주 출력(소유 기록 — 출력 목록)은 그 무리의 출력 뒤에 쓴다.
    constexpr int SavePasses = 4;
    constexpr int FirstExistingPass = 2;
    for (int pass = 0; pass < SavePasses; ++pass) {
        if (pass == FirstExistingPass) {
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
        Result<void> saved = reserveWarnings();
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
    (void)set_.CloseOpened(before.View());
    for (const UniquePtr<ImportRun>& run : runs) {
        run->result->id = run->mainId;
    }

    return Result<void>::Success();
}

Result<void> AssetService::CommitOpenReimport(ImportRun& run, Span<const AssetId> edited,
                                              Span<const AssetId> propagated,
                                              AssetReimportOpenResult& result,
                                              Array<EditorWarning>* warnings,
                                              AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    const auto fail = [&](ErrorCode error, AssetId asset) noexcept {
        result.propagated.Clear();
        result.states.Clear();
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
        if (!made.created) {
            (void)result.states.TryPushBack(rocks::Move(change));
        }
    }

    // 여기부터 실패하지 않는다(모두 열려 있다).
    for (Applied& one : applied) {
        (void)set_.SetImportState(one.id, rocks::Move(one.state));
        (void)set_.MarkDirty(one.id);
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

    auto parsed = ParseLogicalPath(allocator, member.path);
    if (!parsed) {
        return FailImport<void>(failure,
                                parsed.Error() == ErrorCode::InvalidArgument
                                    ? AssetDiagnosticCode::InvalidPath
                                    : AssetDiagnosticCode::None,
                                parsed.Error());
    }

    // 쓰기 보호 마운트(편집기의 `/Engine`)에는 새 출력을 만들 수 없다(EditorPackageSet::Create가
    // 거부한다 — 원본을 읽기 전에 본다, MaterialEditor 5.7절 ME1b4).
    if (set_.ProtectsMount(parsed.Value().GetMount())) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    auto aliases = Aliases(parsed.Value().GetMount(), failure);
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

AssetImporter* AssetService::FindImporter(StringView sourceFile) noexcept {
    auto extension = Path::Extension(sourceFile);
    if (!initialized_ || importers_ == nullptr || !extension) {
        return nullptr;
    }

    AssetImporter* found = importers_->FindByExtension(extension.Value());
    if (found == nullptr || !found->Info().inspectsSource) {
        return found;
    }

    // 새 임포트와 같은 입력이다(7.1절 28 A2m 2항 — 판정한 임포터가 실제로 가져온다).
    const AssetImporterInfo& info = found->Info();
    Array<uint8> bytes(*allocator_);
    ContentHash digest{};
    if (!info.readsSourcesOnDemand &&
        !ReadImportSource(*files_, sourceFile, bytes, digest, info.maxSourceBytes)) {
        return found;
    }

    AssetImportInspection inspection(*allocator_);
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    if (auto inspected = asset_database_detail::InspectImportSource(
            *files_, *found, sourceFile, bytes.View(), true, inspection, code);
        !inspected || inspection.importer.IsEmpty()) {
        return found;
    }

    AssetImporter* chosen = importers_->FindByName(inspection.importer);
    return chosen != nullptr ? chosen : found;
}

Result<void> AssetService::InspectSources(ImportRun& run, Span<const AssetImportSourceInput> given,
                                          bool chooseImporter, AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    if (!run.importer->Info().inspectsSource) {
        return Result<void>::Success();
    }

    // 고정 역할이 하나이므로 주 원본은 판정 순서의 처음이다. 경로는 run.resolved나 부르는 쪽 입력을
    // 가리킨다(resolved가 늘어도 문자열 byte는 그대로다).
    const AssetImportSourceInput main = run.ordered[0];
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error, uint64 detail = 0) noexcept {
        return FailImport<void>(failure, code, error, run.mainId, detail);
    };
    // 하나씩 읽는 임포터는 파일이 있는지만 본다(7.1절 28 A2m 3항 — 큰 파일을 두 번 읽지 않는다).
    LoadedSource source(allocator);
    const AssetImporterInfo& inspector = run.importer->Info();
    if (inspector.readsSourcesOnDemand) {
        bool present = false;
        if (auto checked = files_->FileExists(main.path.Data(), main.path.ByteCount(), present);
            !checked) {
            return fail(AssetDiagnosticCode::InvalidSource, FileErrorCode(checked));
        }

        if (!present) {
            return fail(AssetDiagnosticCode::MissingSource, ErrorCode::NotFound);
        }
    } else if (auto loaded = ReadImportSource(*files_, main.path, source.bytes, source.digest,
                                              inspector.maxSourceBytes, failure);
               !loaded) {
        if (failure != nullptr) {
            failure->asset = run.mainId;
        }

        return loaded;
    } else {
        source.wasRead = true;
    }

    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    auto inspected = asset_database_detail::InspectImportSource(*files_, *run.importer, main.path,
                                                                source.bytes.View(), chooseImporter,
                                                                run.inspection, code);
    if (!inspected) {
        return fail(code, inspected.Error());
    }

    const int32 mainNumber = inspected.Value();

    if (chooseImporter && !run.inspection.importer.IsEmpty()) {
        AssetImporter* chosen = importers_->FindByName(run.inspection.importer);
        if (chosen == nullptr) {
            Log::Error(LogAssetImport,
                       "'{Source}' needs the importer {Importer}, which is not registered",
                       main.path, run.inspection.importer);
            return fail(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported);
        }

        run.importer = chosen;
    }

    // 문서가 가리키는 원본마다 경로를 고른다: 준 것 → 문서 옆 파일 → 기록 → 없음.
    const auto& found = run.inspection.sources;
    Array<AssetImportSourceInput> sources(allocator);
    if (auto reserved = sources.TryReserve(run.ordered.Size() + found.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    Array<int32> numbers(allocator);
    if (auto reserved = numbers.TryReserve(run.ordered.Size() + found.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    // 역할로 찾는 목록들이다(준 것, 판정까지 고른 것, 옛 기록).
    const auto givenRole = [&](usize at) noexcept { return given[at].role; };
    const auto knownRole = [&](usize at) noexcept { return run.ordered[at].role; };
    const auto recordedRole = [&](usize at) noexcept {
        return run.recorded.sources[at].role.View();
    };
    ImportRoleOrder givenOrder(allocator);
    ImportRoleOrder knownOrder(allocator);
    ImportRoleOrder recordedOrder(allocator);
    Result<void> built = givenOrder.Build(given.Size(), givenRole);
    if (built) {
        built = knownOrder.Build(run.ordered.Size(), knownRole);
    }

    if (built) {
        built = recordedOrder.Build(run.recorded.sources.Size(), recordedRole);
    }

    if (!built) {
        return fail(AssetDiagnosticCode::None, built.Error());
    }

    const auto givenPath = [&](StringView role) noexcept {
        const usize at = givenOrder.FindLast(role, givenRole);
        return at == IndexNone ? StringView() : given[at].path;
    };
    const auto knownPath = [&](StringView role) noexcept {
        const usize at = knownOrder.FindLast(role, knownRole);
        return at == IndexNone ? StringView() : run.ordered[at].path;
    };
    // 확인할 수 없는 파일(꺼진 서버·권한 없음)은 없는 파일로 보되, 꼭 있어야 하는 원본의 실패가
    // 원인을 알리도록 lookupError에 남긴다. 이 플랫폼에서 쓸 수 없는 이름(`http://…` 등)은 그냥
    // 없는 파일이다.
    ErrorCode lookupError = ErrorCode::None;
    auto exists = [&](StringView path) noexcept -> Result<bool> {
        bool present = false;
        const auto checked = files_->FileExists(path.Data(), path.ByteCount(), present);
        if (checked) {
            return Result<bool>::Success(present);
        }

        const ErrorCode error = FileErrorCode(checked);
        if (error == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(error);
        }

        if (checked.code != platform::FileCode::InvalidArgument &&
            checked.code != platform::FileCode::Unsupported) {
            lookupError = error;
        }

        return Result<bool>::Success(false);
    };
    auto warn = [&](AssetDiagnosticCode code, uint64 detail) noexcept {
        EditorWarning warning;
        warning.kind = EditorWarningKind::ImportWarning;
        warning.diagnostic.code = code;
        warning.diagnostic.asset = run.mainId;
        warning.diagnostic.detail = detail;
        return run.pending.TryPushBack(warning);
    };
    (void)sources.TryPushBack(main);
    (void)numbers.TryPushBack(mainNumber);
    auto folder = Path::Parent(main.path);
    if (!folder) {
        return fail(AssetDiagnosticCode::InvalidSource, folder.Error());
    }

    for (usize index = 0; index < found.Size(); ++index) {
        const AssetImportFoundSource& one = found[index];
        const StringView role = one.role.View();
        StringView chosen = givenPath(role);
        lookupError = ErrorCode::None;
        if (chosen.IsEmpty()) {
            // 이 플랫폼의 경로로 읽을 수 없는 문서 경로는 없는 파일과 같다.
            auto beside = Path::MakeAbsolute(allocator, folder.Value(), one.path.View());
            if (!beside && beside.Error() == ErrorCode::OutOfMemory) {
                return fail(AssetDiagnosticCode::None, beside.Error());
            }

            if (beside) {
                auto present = exists(beside.Value().View());
                if (!present) {
                    return fail(AssetDiagnosticCode::None, present.Error());
                }

                if (present.Value()) {
                    if (auto kept = run.resolved.TryPushBack(rocks::Move(beside.Value())); !kept) {
                        return fail(AssetDiagnosticCode::None, kept.Error());
                    }

                    chosen = run.resolved[run.resolved.Size() - 1].View();
                }
            }
        }

        if (chosen.IsEmpty()) {
            const StringView recorded = knownPath(role);
            if (!recorded.IsEmpty()) {
                auto present = exists(recorded);
                if (!present) {
                    return fail(AssetDiagnosticCode::None, present.Error());
                }

                chosen = present.Value() ? recorded : StringView();
            }

            // 문서가 이름이 다른 파일을 가리키는데 그 파일이 없다. 다른 자리의 파일을 준 임포트면
            // 맞는 대체지만, 새 파일을 빠뜨린 것일 수도 있으므로 알린다.
            auto recordedName = Path::FileName(chosen);
            auto documentName = Path::FileName(one.path.View());
            if (!chosen.IsEmpty() &&
                (!recordedName || !documentName ||
                 !EqualsIgnoringAsciiCase(recordedName.Value(), documentName.Value()))) {
                Log::Warning(LogAssetImport,
                             "'{Source}' refers to '{Path}', which does not exist; the file of the "
                             "previous import is used instead: '{Recorded}'",
                             main.path, one.path.View(), chosen);
                if (auto pushed = warn(AssetDiagnosticCode::RecordedSourceUsed, index); !pushed) {
                    return fail(AssetDiagnosticCode::None, pushed.Error());
                }
            }
        }

        if (!chosen.IsEmpty()) {
            (void)sources.TryPushBack(AssetImportSourceInput{role, chosen});
            (void)numbers.TryPushBack(one.number);
            continue;
        }

        if (one.required && lookupError != ErrorCode::None) {
            Log::Error(LogAssetImport,
                       "'{Source}' refers to '{Path}', which cannot be read ({Error})", main.path,
                       one.path.View(), ErrorCodeName(lookupError));
            return fail(AssetDiagnosticCode::InvalidSource, lookupError, index);
        }

        if (one.required) {
            Log::Error(LogAssetImport, "'{Source}' refers to '{Path}', which does not exist",
                       main.path, one.path.View());
            return fail(AssetDiagnosticCode::MissingSource, ErrorCode::NotFound, index);
        }

        Log::Warning(LogAssetImport,
                     "'{Source}' refers to '{Path}', which does not exist; it is imported without "
                     "that file",
                     main.path, one.path.View());
        if (auto pushed = warn(AssetDiagnosticCode::MissingSourceIgnored, index); !pushed) {
            return fail(AssetDiagnosticCode::None, pushed.Error());
        }

        // 기록에 있던 원본이면 기록에 남긴다(파일이 돌아오면 다음 재임포트가 다시 쓴다).
        if (!run.member->reimport || run.member->replaceSources) {
            continue;
        }

        const usize recorded = recordedOrder.FindLast(role, recordedRole);
        if (recorded != IndexNone) {
            if (auto pushed = run.keptSources.TryPushBack(&run.recorded.sources[recorded]);
                !pushed) {
                return fail(AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    // 부르는 쪽이 준 역할을 문서가 가리키지 않으면 거부한다(읽지 않을 파일을 조용히 받지 않는다).
    // 기록에만 있는 역할은 버린다.
    const auto chosenRole = [&](usize at) noexcept { return sources[at].role; };
    ImportRoleOrder chosenOrder(allocator);
    if (auto sorted = chosenOrder.Build(sources.Size(), chosenRole); !sorted) {
        return fail(AssetDiagnosticCode::None, sorted.Error());
    }

    for (usize index = 0; index < given.Size(); ++index) {
        const StringView role = given[index].role;
        if (role != main.role && chosenOrder.FindLast(role, chosenRole) == IndexNone) {
            Log::Error(LogAssetImport, "'{Source}' does not refer to a file for the role '{Role}'",
                       main.path, role);
            return fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument,
                        index);
        }
    }

    const AssetImporterInfo& info = run.importer->Info();
    if (sources.Size() + run.keptSources.Size() > info.maxSources) {
        Log::Error(LogAssetImport,
                   "'{Source}' needs {Count} source files; the importer {Importer} reads at most "
                   "{Limit}",
                   main.path, sources.Size() + run.keptSources.Size(), info.name, info.maxSources);
        return fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded);
    }

    Array<usize> order(allocator);
    usize badRole = 0;
    auto checked = OrderImportRoles(allocator, info, sources.Size(), chosenRole, order, badRole);
    if (!checked) {
        return fail(AssetDiagnosticCode::None, checked.Error());
    }

    if (!checked.Value()) {
        return fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument, badRole);
    }

    run.ordered.Clear();
    if (auto reserved = run.ordered.TryReserve(order.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    if (auto reserved = run.numbers.TryReserve(order.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    for (usize index : order) {
        (void)run.ordered.TryPushBack(sources[index]);
        (void)run.numbers.TryPushBack(numbers[index]);
    }

    if (source.wasRead) {
        run.inspected.Emplace(rocks::Move(source));
    }

    return Result<void>::Success();
}

Result<void> AssetService::StageImport(ImportRun& run, Span<const ImportGroupMember> members,
                                       usize memberIndex, Span<const AssetId> before,
                                       Span<const AssetId> groupOwned, TextDiagnostics& diagnostics,
                                       Array<EditorWarning>* warnings,
                                       AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    AssetImportResult& result = *run.result;
    const Span<const TextAssignment> assignments = run.member->assignments;
    AssetImporter* chosen = run.importer;
    const AssetImporterInfo& info = chosen->Info();
    if (auto reserved = run.read.TryReserve(run.ordered.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    if (auto reserved = run.contextSources.TryReserve(run.ordered.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    // 미리 본 임포터가 읽은 주 원본은 하나씩 읽는 임포터에 쓰지 않는다(그 상한도 다르다).
    if (info.readsSourcesOnDemand) {
        run.inspected.Reset();
    }

    uint64 remaining = MaxImportTotalSourceBytes;
    for (usize index = 0; index < run.ordered.Size(); ++index) {
        const AssetImportSourceInput& input = run.ordered[index];
        LoadedSource source(allocator);
        Result<void> step = source.role.TryAssign(input.role);
        if (step) {
            step = source.path.TryAssign(input.path);
        }

        if (!step) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, step.Error());
        }

        if (auto located = run.roots.Locate(input.path, source.location); !located) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidSource, located.Error(),
                                    {}, index);
        }

        // `/Engine` 대상의 원본은 Engine 루트 아래여야 한다(4.7절 6 — 다른 프로젝트에서 재임포트할
        // 수 없는 기록을 막는다).
        if (run.path->GetMount() == AssetMount::Engine &&
            source.location.root.View() != EngineSourceRootName) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidSource,
                                    ErrorCode::InvalidArgument, {}, index);
        }

        source.number = index < run.numbers.Size() ? run.numbers[index] : NoImportSourceNumber;
        const uint64 limit = remaining < info.maxSourceBytes ? remaining : info.maxSourceBytes;
        if (info.readsSourcesOnDemand) {
            // 임포터가 ReadSource로 읽는다(digest·크기는 그때 정한다).
        } else if (index == 0 && run.inspected.HasValue()) {
            // 미리 보기가 읽은 주 원본이다. 미리 본 임포터와 맡은 임포터의 상한이 다를 수 있다.
            if (run.inspected->bytes.Size() > limit) {
                return FailImport<void>(failure, AssetDiagnosticCode::InvalidSource,
                                        ErrorCode::CapacityExceeded, {}, index);
            }

            source.bytes = rocks::Move(run.inspected->bytes);
            source.digest = run.inspected->digest;
        } else if (auto loaded = ReadImportSource(*files_, input.path, source.bytes, source.digest,
                                                  limit, failure);
                   !loaded) {
            if (failure != nullptr) {
                failure->detail = index;
            }

            return loaded;
        }

        remaining -= source.bytes.Size();
        source.size = source.bytes.Size();
        source.wasRead = !info.readsSourcesOnDemand;
        // 번호로 찾은 파일은 주 원본과 같은 폴더라 주 원본의 경고 하나로 알린다.
        const bool sequel = index != 0 && source.number != NoImportSourceNumber;
        if (source.location.absolute && !sequel && warnings != nullptr) {
            EditorWarning warning;
            warning.kind = EditorWarningKind::ImportWarning;
            warning.diagnostic.code = AssetDiagnosticCode::AbsoluteSourcePath;
            warning.diagnostic.asset = run.mainId;
            warning.diagnostic.detail = index;
            if (auto pushed = run.pending.TryPushBack(warning); !pushed) {
                return FailImport<void>(failure, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        (void)run.read.TryPushBack(rocks::Move(source));
    }

    for (const LoadedSource& source : run.read) {
        (void)run.contextSources.TryPushBack(AssetImportSource{
            source.role.View(), source.path.View(), source.bytes.View(), source.number});
    }

    // 옵션과 설정을 첫 이름으로 나눈다(등록이 이름 충돌을 막았다 — 타입 lease는 표가 쥔다).
    const TypeLease& output = *importers_->OutputType(*chosen);
    OptionsValue& options = run.options;
    if (const TypeLease* optionsType = importers_->OptionsType(*chosen); optionsType != nullptr) {
        if (auto made = options.Make(*optionsType); !made) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, made.Error());
        }
    }

    Array<TextAssignment> optionAssignments(allocator);
    Array<TextAssignment> settingAssignments(allocator);
    if (auto reserved = optionAssignments.TryReserve(assignments.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    if (auto reserved = settingAssignments.TryReserve(assignments.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    for (const TextAssignment& assignment : assignments) {
        const StringView name = FirstName(assignment.path);
        PropertyPathBuffer probe;
        if (options.Get() != nullptr && ParsePropertyPath(options.Lease(), name, probe)) {
            (void)optionAssignments.TryPushBack(assignment);
        } else if (run.gate == nullptr && ParsePropertyPath(output, name, probe)) {
            // 열린 채 재임포트는 설정을 받지 않는다(Details가 실행 취소되는 편집으로 고친다).
            (void)settingAssignments.TryPushBack(assignment);
        } else {
            return FailImport<void>(failure, AssetDiagnosticCode::UnknownProperty,
                                    ErrorCode::InvalidArgument, {}, assignment.sourceIndex);
        }
    }

    AssetTextResolver resolver(allocator, set_, index_, warnings);
    resolver.SetAliases(&aliasLookup_);
    const TextCodecOptions codec = asset_database_detail::CodecOptions(set_, resolver);
    if (options.Get() != nullptr) {
        const AssignmentTarget target = AssignmentTarget::Value(
            set_.Registry(), set_.Access(), options.Lease(), options.Get(), allocator);
        // 재임포트: 기록 옵션(JSON)을 먼저 대입한다(명시 대입만 바꾼다 — 16.1절).
        if (!run.recordedOptions.IsEmpty()) {
            if (auto applied = ApplyRecordedOptions(allocator, target, options.Lease(),
                                                    run.recordedOptions, codec, diagnostics);
                !applied) {
                return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                        applied.Error());
            }
        }

        if (!optionAssignments.IsEmpty()) {
            auto prepared = reflection_text::PrepareAssignments(target, optionAssignments.View(),
                                                                codec, diagnostics);
            if (!prepared) {
                return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                        prepared.Error());
            }

            if (auto published = prepared.Value().Publish(); !published) {
                return FailImport<void>(failure, AssetDiagnosticCode::None, published.Error());
            }
        }

        StringBuilder<OptionsJsonBytes> text(allocator);
        JsonWriter writer(text);
        Result<void> written = reflection_text::ExportJson(target, writer, codec);
        if (written) {
            written = writer.Finish();
        }

        if (!written) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, written.Error());
        }

        RecordBuilder record(allocator, options.Lease().Id(), options.Lease().Schema().version);
        if (auto added = record.AddField(
                ImportOptionsTextField, WireType::String,
                Span<const uint8>(reinterpret_cast<const uint8*>(text.View().Data()),
                                  text.View().ByteCount()));
            !added) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, added.Error());
        }

        auto built = record.Build();
        if (!built) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, built.Error());
        }

        run.optionsRecord = rocks::Move(built.Value());
    } else if (!run.recordedOptions.IsEmpty()) {
        // 옵션 없는 임포터에 옵션 기록이 있다(임포터 버전이 옵션을 뺐다 — 다시 임포트한다).
        return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                ErrorCode::InvalidArgument);
    }

    // 임포터 호출(실패하면 묶음이 이번에 연 것을 닫는다).
    auto createdContext = UniquePtr<ImportContext>::TryMake(
        allocator, allocator, set_, *types_, index_, *run.aliases, run.path->Text(), info,
        run.contextSources.View(), static_cast<const void*>(options.Get()), run.mainId,
        warnings != nullptr ? &run.pending : nullptr, run.member->reimport, run.previousTags);
    if (!createdContext) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, createdContext.Error(),
                                run.mainId);
    }

    run.context = rocks::Move(createdContext.Value());
    ImportContext& context = *run.context;
    context.SetSourceFiles(*files_, run.read.View(), importBulkBytes_);
    context.SetGroup(members, memberIndex);
    context.SetWriteGate(run.gate);
    context.SetOpenBefore(before);
    context.SetGroupOwned(groupOwned);
    context.SetRequestedOutputs(run.member->ids.outputs);
    for (const ImportRun::Existing& existing : run.existing) {
        if (auto added = context.AddExisting(existing.key.View(), existing.path.View(), existing.id,
                                             existing.type, existing.asset, existing.created);
            !added) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, added.Error(), run.mainId);
        }
    }

    Result<void> imported = Result<void>::Success();
    {
        ImportProgressReport progress;
        context.SetProgress(&progress);
        imported = chosen->Import(context);
        context.SetProgress(nullptr);
    }

    if (!imported) {
        AssetDiagnostic diagnostic = context.LastFailure();
        if (diagnostic.error != imported.Error()) {
            diagnostic = AssetDiagnostic{};
            diagnostic.error = imported.Error();
            diagnostic.asset = run.mainId;
        }

        if (failure != nullptr) {
            *failure = diagnostic;
        }

        return Result<void>::Failure(diagnostic.error);
    }

    // 임포터가 쓰기 거부를 삼켰어도 실패다(기록하지 않은 쓰기나 빠진 출력이 성공으로 남지 않게).
    if (run.gate != nullptr && run.gate->Refusal() != nullptr) {
        const AssetDiagnostic& refusal = *run.gate->Refusal();
        if (failure != nullptr) {
            *failure = refusal;
        }

        return Result<void>::Failure(refusal.error);
    }

    // 읽지 않은 원본은 기록에 쓸 digest가 없다(임포터의 잘못이다).
    for (usize index = 0; index < run.read.Size(); ++index) {
        if (!run.read[index].wasRead) {
            Log::Error(LogAssetImport, "The importer {Importer} did not read '{Source}'", info.name,
                       run.read[index].path.View());
            return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                    run.mainId, index);
        }
    }

    const MadeOutput* main = nullptr;
    for (const MadeOutput& made : context.Outputs()) {
        main = made.key.IsEmpty() && made.used ? &made : main;
    }

    if (main == nullptr) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                run.mainId);
    }

    // 지정 출력 키는 모두 그 id로 새로 만들어졌어야 한다(7.1절 22 A2g — 조용히 무시하지 않는다,
    // 저장·전파 전이라 아무것도 쓰지 않는다).
    const Span<const AssetImportOutputId> requested = run.member->ids.outputs;
    for (usize index = 0; index < requested.Size(); ++index) {
        bool made = false;
        for (const MadeOutput& output : context.Outputs()) {
            made = made || (output.used && output.key.View() == requested[index].key &&
                            output.id == requested[index].id);
        }

        if (!made) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                    ErrorCode::InvalidArgument, run.mainId, index);
        }
    }

    // 기록 원본이 잠시 없어 이번에 만들지 못한 출력일 수 있으면 기록에 남긴다(어느 출력이 어느
    // 원본의 것인지는 임포터만 안다 — 온전한 재임포트가 정리한다, MeshEditor 10.12절 6).
    auto keeps = [&run](const MadeOutput& made) noexcept {
        bool kept = false;
        for (const ImportOutput& output : run.recorded.outputs) {
            kept = kept || output.asset == made.id;
        }

        return kept && !run.keptSources.IsEmpty();
    };

    // 재임포트: 기록에 있는데 이번에 청하지 않은 기존 출력은 고아다(그 패키지는 그대로 — 16.1절).
    if (warnings != nullptr) {
        for (const MadeOutput& made : context.Outputs()) {
            if (made.used || made.key.IsEmpty() || keeps(made)) {
                continue;
            }

            EditorWarning warning;
            warning.kind = EditorWarningKind::OrphanedOutput;
            warning.diagnostic.code = AssetDiagnosticCode::OrphanedOutput;
            warning.diagnostic.asset = made.id;
            warning.diagnostic.related = run.mainId;
            if (auto pushed = run.pending.TryPushBack(warning); !pushed) {
                return FailImport<void>(failure, AssetDiagnosticCode::None, pushed.Error(),
                                        run.mainId);
            }
        }
    }

    // 설정(주 출력의 저장 속성).
    if (!settingAssignments.IsEmpty()) {
        auto prepared = reflection_text::PrepareAssignments(
            AssignmentTarget::Live(set_.Registry(), set_.Access(), main->asset),
            settingAssignments.View(), codec, diagnostics);
        if (!prepared) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, prepared.Error(),
                                    run.mainId);
        }

        if (auto published = prepared.Value().Publish(); !published) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, published.Error(),
                                    run.mainId);
        }

        // 사용자 설정 대입은 override 집합에 기록한다(A5b — 임포터가 쓴 출력은 기록하지 않는다). 이
        // 단계의 실패는 임포트 실패라 아무것도 저장하지 않는다.
        OverrideSet pending(allocator);
        auto lease = set_.Registry().AcquireType(set_.Access(), main->asset);
        Result<void> recorded = lease ? asset_database_detail::PlanAssignmentOverrides(
                                            lease.Value(), settingAssignments.View(), pending)
                                      : Result<void>::Failure(lease.Error());
        if (recorded) {
            recorded = set_.ReserveOverrides(main->asset, pending);
        }

        if (!recorded) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, recorded.Error(),
                                    run.mainId);
        }

        set_.MergeOverrides(main->asset, pending);
    }

    // 설정 정규화(12.12절 — UE ValidateSettingsAfterImportOrEdit): 임포터의 기본값·재임포트 규칙과
    // 사용자 설정 대입 뒤, 검증·저장 전이다(대입이 없어도 부른다).
    {
        Array<StringView> assigned(allocator);
        Result<void> normalized =
            asset_database_detail::CollectAssignedFields(settingAssignments.View(), assigned);
        if (normalized) {
            normalized = set_.NormalizeSettings(main->asset, run.mainId, assigned.View());
        }

        if (!normalized) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, normalized.Error(),
                                    run.mainId);
        }
    }

    // 결과·기록 입력·소유 기록 byte를 만든다(저장 사이에 할당이 실패하지 않게).
    Result<void> step = run.recordSources.TryReserve(run.read.Size() + run.keptSources.Size());
    if (step) {
        step = run.recordOutputs.TryReserve(context.Outputs().Size());
    }

    if (step) {
        step = run.recordTags.TryReserve(context.Tags().Size());
    }

    if (step) {
        step = result.path.TryAssign(main->path.View());
    }

    if (step) {
        step = result.outputs.TryReserve(context.Outputs().Size());
    }

    if (step) {
        step = result.edited.TryReserve(context.Edited().Size());
    }

    // 고친 다른 에셋(7.1절 20 A2f4 — 경로는 색인 항목의 논리 경로, EditAsset이 고유함을 확인했다).
    for (const EditedAsset& edited : context.Edited()) {
        if (!step) {
            break;
        }

        // 저장하지 않은 새 패키지와 파일이 사라졌다고 표시한 패키지는 색인에 없다(열린 채
        // 재임포트만 고친다).
        const EditorPackageInfo* info = set_.Find(edited.id);
        AssetImportOutput entry(allocator);
        if (info != nullptr && info->unsaved) {
            step = entry.path.TryAssign(info->logicalPath.View());
        } else if (info != nullptr && info->missing) {
            auto path = layout_->TryMakeLogicalPath(info->mount, info->fileName.View());
            step = path ? entry.path.TryAssign(path.Value().Text())
                        : Result<void>::Failure(path.Error());
        } else if (auto found = index_.FindById(edited.id); found) {
            step = entry.path.TryAssign(found.Value()->path.View());
        } else {
            step = Result<void>::Failure(found.Error());
        }

        entry.id = edited.id;
        if (step) {
            (void)result.edited.TryPushBack(rocks::Move(entry));
        }
    }

    for (const MadeOutput& made : context.Outputs()) {
        if (!step || made.key.IsEmpty() || !made.used) {
            continue;
        }

        AssetImportOutput entry(allocator);
        step = entry.key.TryAssign(made.key.View());
        if (step) {
            step = entry.path.TryAssign(made.path.View());
        }

        entry.id = made.id;
        if (step) {
            (void)result.outputs.TryPushBack(rocks::Move(entry));
        }
    }

    if (!step) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, step.Error(), run.mainId);
    }

    for (const LoadedSource& source : run.read) {
        (void)run.recordSources.TryPushBack(
            ImportSourceInput{source.role.View(), source.location.root.View(),
                              source.location.relative.View(), source.digest, source.size});
    }

    for (const ImportSource* source : run.keptSources) {
        (void)run.recordSources.TryPushBack(
            ImportSourceInput{source->role.View(), source->root.View(), source->relativePath.View(),
                              source->hash, source->bytes});
    }

    for (const MadeOutput& made : context.Outputs()) {
        if (made.used || keeps(made)) {
            (void)run.recordOutputs.TryPushBack(
                ImportOutputInput{made.key.View(), made.id, made.type});
        }
    }

    // 임포터 태그(A2f3a)를 기록 입력으로 옮긴다.
    for (const ImportTag& tag : context.Tags()) {
        (void)run.recordTags.TryPushBack(ImportTagInput{tag.key.View(), tag.value.View()});
    }

    ImportRecordInput owned;
    owned.owner = run.mainId;
    owned.tags = run.recordTags.View();
    owned.importerId = info.id;
    owned.importerName = info.name;
    owned.tagPrefix = info.tagPrefix;
    owned.importerVersion = info.version;
    owned.sources = run.recordSources.View();
    owned.options = run.optionsRecord.View();
    owned.outputs = run.recordOutputs.View();
    auto record = WriteImportRecord(allocator, run.mainId, owned);
    if (!record) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, record.Error(), run.mainId);
    }

    run.ownedRecord = rocks::Move(record.Value());
    return Result<void>::Success();
}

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
                                                Span<const AssetId> before,
                                                AssetImporter*& importer,
                                                AssetDiagnostic* failure) noexcept {
    const AssetId mainId = main.id;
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

Result<void> AssetService::PrepareReimport(ImportRun& run, Span<const AssetId> before, bool open,
                                           Array<EditorWarning>* warnings,
                                           AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    const AssetImportGroupMember& member = *run.member;
    const Span<const AssetImportSourceInput> overrides = member.sources;
    if (!member.importer.IsEmpty()) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto parsed = ParseLogicalPath(allocator, member.path);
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
    if (set_.ProtectsMount(parsed.Value().GetMount())) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::PermissionDenied,
                                mainId);
    }

    // 열린 채 재임포트는 기록·출력을 연 패키지에서 판정한다(디스크 색인은 저장하지 않은 앞선
    // 재임포트를 모른다 — MeshEditor 10.10절 2).
    AssetImporter* importer = nullptr;
    if (!open) {
        if (auto judged = JudgeIndexedReimport(main, before, importer, failure); !judged) {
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
    // 미해결 import가 있으면 저장할 수 없다(asset-set과 같다 — 복제·ID 수정과 같은 규칙).
    if (!mainInfo->unresolved.IsEmpty()) {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->code = AssetDiagnosticCode::MissingDependency;
            failure->error = ErrorCode::InvalidArgument;
            failure->asset = mainId;
            failure->related = mainInfo->unresolved[0].target;
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (open && mainInfo->importRecord.IsEmpty()) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                mainId);
    }

    auto record = ReadImportRecord(allocator, mainId, mainInfo->importRecord.View());
    if (!record) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, record.Error(), mainId);
    }

    run.recorded = rocks::Move(record.Value());
    const ImportRecord& recorded = run.recorded;
    // 판정은 색인 요약으로 했다 — 파일 기록이 그 요약과 다르면(색인 뒤 밖에서 바뀜) 판정하지 않은
    // 출력을 열 수 있으므로 거부한다(Open의 다른 id와 같은 ExternalModification / StaleHandle).
    // owner는 따로 보지 않는다 — 소유 기록이 아니게 바뀌면 임포터 id가 비어 다르다.
    // 열린 채 재임포트는 색인과 견주지 않고 연 기록으로 같은 판정을 한다(파일이 밖에서 바뀌었는지는
    // CheckWritable이 지문으로 본다).
    if (open) {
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
    if (member.replaceSources) {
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
            step = run.existing.TryPushBack(rocks::Move(adopted));
        }

        if (!step) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, step.Error(), mainId);
        }
    }

    run.path.Emplace(rocks::Move(parsed.Value()));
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

    // 이미 있는 출력은 임포터를 부르기 전에 모두 본다(하나라도 저장할 수 없으면 쓰지 않는다).
    if (auto writable = set_.CheckWritable(id, failure); !writable) {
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
