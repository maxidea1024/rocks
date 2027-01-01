#include "PackageAccess.h"
#include "PackageInternal.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/BulkData.generated.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <Core/Assert.h>

namespace rocks {

namespace {

using namespace package_detail;

constexpr uint32 EditorOnlyFlag = static_cast<uint32>(FieldFlags::EditorOnly);
constexpr uint32 RequiredFlag = static_cast<uint32>(FieldFlags::Required);

ObjectGraphLoadOptions StageOptions(const PackageLoadOptions& options,
                                    detail::PackageLoadHooks& hooks) noexcept {
    ObjectGraphLoadOptions load;
    load.limits = options.limits;
    load.hooks = &hooks;
    if (options.read.expectedKind == PackageKind::Cooked) {
        // 쿠킹 데이터는 정확히 일치해야 한다(AS 5.3절): 모르는 필드·더 새 버전 거부, EditorOnly
        // 필드 없음.
        load.policy.unknownField = UnknownFieldPolicy::Reject;
        load.policy.newerVersion = NewerVersionPolicy::Reject;
        load.policy.excludedFlags = EditorOnlyFlag;
    } else {
        // 에디터 패키지는 더 새 데이터를 읽기 전용으로 연다(모르는 필드는 진단 후 건너뛰기).
        load.policy.unknownField = UnknownFieldPolicy::SkipAndReport;
        load.policy.newerVersion = NewerVersionPolicy::LoadNewerSkippingUnknown;
        // 형이 바뀐 필드도 모르는 필드처럼 건너뛰고 읽기 전용으로 연다(Docs/Design/ScriptRuntime/
        // 39-EI6f3c.ko.md 32.131절 c2-D4 — 저장하면 옛 값을 잃는다).
        load.policy.retypedField = RetypedFieldPolicy::SkipAndReport;
        // 풀리지 않은 이벤트 바인딩은 보존해 다시 저장할 때 잃지 않는다(Docs/Design/
        // EventReflection.ko.md ED24 — 쿠킹 데이터는 쿠킹이 거부했으므로 없다).
        load.keepUnresolvedEventBindings = true;
        // 끊긴 참조의 자리를 모은다(AS 7.1절 33 — InstantiatePackages가 달라고 할 때만).
        load.droppedReference = &detail::PackageLoadHooks::NoteDropped;
        load.droppedReferenceUser = &hooks;
    }

    return load;
}

// type의 기본값이 저장 당시와 다르거나 지금 만들 수 없는지다(에디터 패키지만 — 쿠킹은 reader가
// 거부한다).
bool DefaultsAreStale(const PackageContents& contents, TypeId type) noexcept {
    for (TypeId changed : contents.changedDefaults) {
        if (changed == type) {
            return true;
        }
    }

    for (const PackageUnavailableDefaults& unavailable : contents.unavailableDefaults) {
        if (unavailable.type == type) {
            return true;
        }
    }

    return false;
}

// 그래프 단계 오류를 진단으로 분류한다.
template <class T>
Result<T> ClassifyGraphFailure(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
    switch (error) {
    case ErrorCode::OutOfMemory:
    case ErrorCode::ShuttingDown:
    case ErrorCode::WrongThread:
    case ErrorCode::WrongContext:
    case ErrorCode::Busy:
        return FailAsset<T>(failure, AssetDiagnosticCode::None, error, asset,
                            static_cast<uint32>(PackageSectionKind::Objects), 0);
    case ErrorCode::NotFound:
    case ErrorCode::Unsupported:
        return FailAsset<T>(failure, AssetDiagnosticCode::UnsupportedVersion, error, asset,
                            static_cast<uint32>(PackageSectionKind::Objects), 0);
    default:
        // 그래프 입력(노드·import 표)은 모두 패키지 byte에서 온다 — 그래프의 인자 위반도 손상이다
        // (AssetSystem 19장).
        return FailAsset<T>(failure, AssetDiagnosticCode::CorruptPackage,
                            error == ErrorCode::InvalidArgument ? ErrorCode::CorruptData : error,
                            asset, static_cast<uint32>(PackageSectionKind::Objects), 0);
    }
}

// 이 패키지가 비운 참조를 sites에 옮긴다. 기록 records는 이 패키지의 것만이고 import 순이다. 에셋
// 전체가 풀리지 않으면 첫 import에만 기록이 있으므로, 앞에서 가장 가까운 기록이 그 참조의 것이다.
Result<void> AppendUnresolvedSites(const detail::PackageLoadHooks& hooks, AssetId package,
                                   Span<const ObjectHandle> nodes,
                                   Span<const PackageUnresolvedImport> records,
                                   Array<PackageUnresolvedSite>& sites) noexcept {
    for (const detail::PackageLoadHooks::DroppedUse& use : hooks.droppedUses) {
        const PackageUnresolvedImport* record = nullptr;
        for (const PackageUnresolvedImport& one : records) {
            if (one.import <= use.import) {
                record = &one;
            }
        }

        ROCKS_ASSERT(record != nullptr && use.objectIndex < nodes.Size());

        PackageUnresolvedSite site(sites.GetAllocator());
        site.package = package;
        site.target = record->target;
        site.object = nodes[use.objectIndex];
        const Span<const PathStep> path(hooks.droppedSteps.Data() + use.start, use.length);
        if (auto copied = site.path.TryAppend(path); !copied) {
            return copied;
        }

        if (auto pushed = sites.TryPushBack(Move(site)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// resolver가 준 handle이 asset의 공개된 Package인지 본다. null·회수된 handle·Package가 아닌
// 객체·다른 AssetId는 InvalidArgument다.
Result<void> CheckResolvedPackage(ConstructionContext& transaction, ObjectHandle handle,
                                  AssetId asset) noexcept {
    // 월드가 동기 로드를 요청해도 참조 대상 패키지는 에셋 Registry의 문맥에서 읽는다.
    ObjectAccessScope scope(transaction.Access());
    auto borrow = transaction.Registry().Resolve<Package>(transaction.Access(), handle);
    if (!borrow) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    if (!(pointer.Value()->Id() == asset)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace

namespace detail {

PackageLoadHooks::PackageLoadHooks(Allocator& allocator, bool cooked, bool collectPresent) noexcept
    : softUses(allocator), bulkUses(allocator), droppedUses(allocator), droppedSteps(allocator),
      presentObjects(allocator), presentStarts(allocator), presentLengths(allocator),
      presentIds(allocator), cooked_(cooked), collectPresent_(collectPresent) {
    observed_[0] = GeneratedType<BulkDataRef>::Id();
}

Result<void> PackageLoadHooks::NotePresent(const PresentInfo& info) noexcept {
    if ((!collectPresent_ && !trackPresent_) || info.path.IsEmpty()) {
        return Result<void>::Success();
    }

    // 원소·key 단계가 있는 경로(배열·Map 값·Optional·InstancedStruct 안 struct의 멤버)는 담지
    // 않는다 — 그 필드 자체의 present가 최상위에서 따로 오고, 단위는 그 필드다(컨테이너 원소 수만큼
    // 쌓이지 않게).
    for (const PathStep& entry : info.path) {
        if (entry.selector != PathSelector::None) {
            return Result<void>::Success();
        }
    }

    // 자리를 먼저 모두 잡는다(실패하면 로드가 할당 실패다).
    Result<void> step = presentIds.TryReserve(presentIds.Size() + info.path.Size());
    if (step) {
        step = presentObjects.TryReserve(presentObjects.Size() + 1);
    }

    if (step) {
        step = presentStarts.TryReserve(presentStarts.Size() + 1);
    }

    if (step) {
        step = presentLengths.TryReserve(presentLengths.Size() + 1);
    }

    if (!step) {
        return step;
    }

    (void)presentObjects.TryPushBack(info.objectIndex);
    (void)presentStarts.TryPushBack(static_cast<uint32>(presentIds.Size()));
    (void)presentLengths.TryPushBack(static_cast<uint32>(info.path.Size()));
    for (const PathStep& entry : info.path) {
        (void)presentIds.TryPushBack(entry.fieldId);
    }

    return Result<void>::Success();
}

Result<void> PackageLoadHooks::NoteDropped(const GraphDroppedReference& dropped,
                                           void* user) noexcept {
    auto& self = *static_cast<PackageLoadHooks*>(user);
    // 패키지 로드는 노드를 건너뛰지 않으므로 외부 참조만 온다.
    if (!self.collectDropped || !dropped.external) {
        return Result<void>::Success();
    }

    const DroppedUse use{.objectIndex = dropped.objectIndex,
                         .import = dropped.target - 1,
                         .start = static_cast<uint32>(self.droppedSteps.Size()),
                         .length = static_cast<uint32>(dropped.path.Size())};
    if (auto appended = self.droppedSteps.TryAppend(dropped.path); !appended) {
        return appended;
    }

    return self.droppedUses.TryPushBack(use);
}

Result<void> PackageLoadHooks::Report(const FieldDiagnostic& diagnostic) noexcept {
    switch (diagnostic.kind) {
    case FieldDiagnosticKind::UnknownField:
    case FieldDiagnosticKind::NewerVersion:
    case FieldDiagnosticKind::RetypedField:
        sawNewer = true;
        return Result<void>::Success();
    case FieldDiagnosticKind::RequiredMissing:
        ++missingRequired;
        // 쿠킹 패키지는 writer가 Required null을 거부하므로 누락은 손상이다.
        return cooked_ ? Result<void>::Failure(ErrorCode::CorruptData) : Result<void>::Success();
    case FieldDiagnosticKind::EventBindingDropped:
        ++droppedEventBindings;
        return Result<void>::Success();
    case FieldDiagnosticKind::EventBindingUnresolved:
        ++unresolvedEventBindings;
        return Result<void>::Success();
    default:
        return Result<void>::Success();
    }
}

Result<void> PackageLoadHooks::CollectSoftReference(const SoftReferenceInfo& info) noexcept {
    SoftUse use;
    use.asset = info.asset;
    use.editorOnly = (info.effectiveFlags & EditorOnlyFlag) != 0;
    use.required = (info.effectiveFlags & RequiredFlag) != 0;
    return softUses.TryPushBack(use);
}

Span<const TypeId> PackageLoadHooks::ObservedStructs() noexcept {
    return Span<const TypeId>(observed_, 1);
}

Result<void> PackageLoadHooks::ObserveStruct(const FieldCodecFrame& frame, TypeId type,
                                             const void* nativeKey, const void* value) noexcept {
    (void)frame;
    (void)nativeKey;
    if (!(type == observed_[0])) {
        return Result<void>::Success();
    }

    const BulkDataRef& ref = *static_cast<const BulkDataRef*>(value);
    if (ref.IsEmpty()) {
        // 빈 값의 크기·해시는 0이다(AS 5.7절 14 — writer가 쓰지 않는 값이라 Objects 손상).
        return IsMalformedEmptyBulkRef(ref.rawBytes, ref.hash)
                   ? Result<void>::Failure(ErrorCode::CorruptData)
                   : Result<void>::Success();
    }

    return bulkUses.TryPushBack(BulkUse{ref.bulkId, ref.rawBytes, ref.hash});
}

} // namespace detail

PackageLoadState::PackageLoadState(Allocator& allocator, ObjectRegistry& registry,
                                   TypeRegistry& types, const ObjectAccessContext& access,
                                   const PackageLoadOptions& options) noexcept
    : allocator_(allocator), registry_(registry), types_(types), options_(options),
      hooks_(allocator, options.read.expectedKind == PackageKind::Cooked, options.collectPresent),
      stage_(allocator, registry, types, access, StageOptions(options, hooks_)), file_(allocator),
      buffers_(allocator), contents_(allocator), nodes_(allocator), importTypes_(allocator),
      hardTypes_(allocator), exportSoft_(allocator), bulkBytes_(allocator), bulkSlots_(allocator) {
    options_.read.types = &types;
}

PackageLoadState::~PackageLoadState() = default;

Result<void> PackageLoadState::Prepare(Array<uint8>&& file, AssetDiagnostic* failure) noexcept {
    if (attempted_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    attempted_ = true;
    file_ = Move(file);
    auto read = ReadPackage(allocator_, file_.View(), options_.read, failure);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    contents_ = Move(read.Value());
    return PrepareContents(failure);
}

Result<void> PackageLoadState::Prepare(PackageRangeReader& reader,
                                       AssetDiagnostic* failure) noexcept {
    if (attempted_ || options_.bulk != PackageBulkMode::Defer) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    attempted_ = true;
    auto read = ReadPackageForEdit(allocator_, reader, options_.read, failure);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    buffers_ = Move(read.Value().buffers);
    contents_ = Move(read.Value().contents);
    return PrepareContents(failure);
}

Result<void> PackageLoadState::SetBulkStore(UniquePtr<PackageBulkStore>& store) noexcept {
    if (options_.bulk != PackageBulkMode::Defer || !prepared_ || instantiated_ ||
        store.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bulkStore_ = Move(store);
    return Result<void>::Success();
}

Result<void> PackageLoadState::PrepareContents(AssetDiagnostic* failure) noexcept {
    const AssetId asset = contents_.header.assetId;
    readOnly_ = contents_.readOnly;
    // 현재 클래스가 없는 export 타입(미등록·클래스가 아닌 타입 id)은 reader 판정으로 거부한다 —
    // 객체를 만들 클래스가 없다(AS 5.7절 18). 그래프 1단계의 TypeMismatch는 Record 손상에서도
    // 나므로 그 분류로 판정하지 않는다.
    if (contents_.unavailableExportType) {
        return FailAsset<void>(failure, AssetDiagnosticCode::UnsupportedVersion,
                               ErrorCode::Unsupported, asset,
                               static_cast<uint32>(PackageSectionKind::Summary), 0);
    }

    if (auto checked = CheckDeclaredSubobjects(failure); !checked) {
        return checked;
    }

    // 그래프 노드 표·import 타입.
    if (!nodes_.TryReserve(contents_.exports.Size()) ||
        !importTypes_.TryReserve(contents_.imports.Size()) ||
        !hardTypes_.TryResize(contents_.imports.Size())) {
        return FailAsset<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, asset);
    }

    for (const PackageExportEntry& entry : contents_.exports) {
        GraphNodeDesc node;
        node.type = entry.type;
        node.outer = entry.outerIndex;
        node.name = entry.name;
        node.subobjectId = entry.subobjectId;
        (void)nodes_.TryPushBack(node);
    }

    for (const PackageImportEntry& entry : contents_.imports) {
        (void)importTypes_.TryPushBack(entry.type);
    }

    // 대표 에셋 Asset 파생 판정에 쓸 lease다(그래프 뒤 CrossCheck가 판정한다 — 그 사이
    // TypeRegistry가 닫혀도 이 lease로 판정한다). 조회 실패(Shutdown이 먼저 세운 ShuttingDown 등)는
    // 그 오류 그대로다(AS 5.3절, 5.7절 19).
    auto representativeType = types_.Acquire(contents_.exports[0].type);
    if (!representativeType) {
        return FailAsset<void>(failure, AssetDiagnosticCode::None, representativeType.Error(),
                               asset, static_cast<uint32>(PackageSectionKind::Exports), 1);
    }

    // bulk 압축 해제·SHA-256 확인(Defer는 저장소의 지연 읽기가 한다).
    if (options_.bulk == PackageBulkMode::Decode) {
        if (auto decoded = DecodePackageBulk(contents_, bulkBytes_, bulkSlots_,
                                             options_.maxBulkRawBytes, failure);
            !decoded) {
            return decoded;
        }
    }

    // sidecar·선택 sidecar 정보를 Package로 넘길 사본으로 둔다(AS 20.6 2·21.1 5 — 범위 읽기
    // 손잡이).
    for (uint32 file = 0; file < SidecarKindCount; ++file) {
        const SidecarKind kind = static_cast<SidecarKind>(file);
        if (!SidecarPresent(contents_, kind)) {
            continue;
        }

        const PackageSidecarInfo& info = SidecarInfo(contents_, kind);
        const uint32 section = static_cast<uint32>(SidecarSectionKind(kind));
        auto sidecar = UniquePtr<PackageSidecarState>::TryMake(allocator_, allocator_);
        if (!sidecar) {
            return FailAsset<void>(failure, AssetDiagnosticCode::None, sidecar.Error(), asset,
                                   section, 0);
        }

        PackageSidecarState& state = *sidecar.Value();
        state.fileBytes = info.fileBytes;
        state.hash = info.hash;
        state.hashBlockBytes = info.hashBlockBytes;
        state.header = ExpectedSidecarHeader(contents_, kind);
        if (auto copied = state.blockHashes.TryAppend(info.blockHashes); !copied) {
            return FailAsset<void>(failure, AssetDiagnosticCode::None, copied.Error(), asset,
                                   section, 0);
        }

        (kind == SidecarKind::Optional ? optionalSidecar_ : sidecar_) = Move(sidecar.Value());
    }

    // 레코드 Soft 참조(29.27절 c-D3) — 그래프 1단계 전에 present 수집을 정한다.
    Array<TypeLease> leases(allocator_);
    if (auto noted = NoteRecordSoftReferences(leases, failure); !noted) {
        return noted;
    }

    // 그래프 1단계(Registry에 닿지 않는다 — worker에서 해도 된다).
    ObjectGraphInput input;
    input.bytes = contents_.objects;
    input.nodes = nodes_.View();
    input.hasBase = true;
    input.base = OuterSummary::ForNewOutermost(true);
    input.importTypes = importTypes_.View();
    if (auto valid = stage_.Validate(input); !valid) {
        return ClassifyGraphFailure<void>(failure, valid.Error(), asset);
    }

    // 쿠킹은 reader가 읽기 전용으로 표시하지 않고(더 새 데이터는 UnsupportedVersion), 그래프
    // 1단계도 쿠킹 정책이라 모르는 필드·더 새 버전을 진단 대신 실패로 끝낸다.
    readOnly_ = readOnly_ || hooks_.sawNewer;
    ROCKS_ASSERT(contents_.header.kind != PackageKind::Cooked || !readOnly_);

    if (auto checked = CrossCheck(failure, representativeType.Value()); !checked) {
        return checked;
    }

    prepared_ = true;
    return Result<void>::Success();
}

// 타입의 기본값 레코드다. 레코드 없음·실패는 기준 값이 없다는 뜻이라 null이다(실패의 판정은 reader
// 몫이다).
Result<const ClassDefaults*>
PackageLoadState::RecordDefaults(const TypeLease& type) const noexcept {
    auto status = ClassifyClassDefaults(type, allocator_);
    if (!status) {
        return Result<const ClassDefaults*>::Failure(status.Error());
    }

    return Result<const ClassDefaults*>::Success(status.Value().defaults);
}

Result<const ClassDefaults*>
PackageLoadState::DeclaredDefaults(const TypeLease& owner,
                                   const PackageExportEntry& entry) const noexcept {
    using Out = Result<const ClassDefaults*>;
    ClassDefaultsDiagnostic why;
    auto declared = AcquireSubobjectDefaults(owner, allocator_, &why);
    if (!declared) {
        return IsRememberedClassDefaultsFailure(why) ? Out::Success(nullptr)
                                                     : Out::Failure(declared.Error());
    }

    const Span<const SubobjectSchema> table = owner.Schema().subobjects;
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].id == entry.subobjectId) {
            // 타입이 다르면 그래프 1단계가 거부한다.
            return Out::Success(table[index].type == entry.type ? &declared.Value()[index]
                                                                : nullptr);
        }
    }

    return Out::Success(nullptr);
}

Result<void> PackageLoadState::NoteRecordSoftReferences(Array<TypeLease>& leases,
                                                        AssetDiagnostic* failure) noexcept {
    const AssetId asset = contents_.header.assetId;
    const ClassDefaultsConfiguration configuration = contents_.header.kind == PackageKind::Cooked
                                                         ? ClassDefaultsConfiguration::Cooked
                                                         : ClassDefaultsConfiguration::Editor;
    if (!exportSoft_.TryResize(contents_.exports.Size()) ||
        !leases.TryReserve(contents_.exports.Size())) {
        return FailAsset<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, asset);
    }

    bool any = false;
    for (usize index = 0; index < contents_.exports.Size(); ++index) {
        auto lease = types_.Acquire(contents_.exports[index].type);
        if (!lease) {
            return FailAsset<void>(failure, AssetDiagnosticCode::None, lease.Error(), asset,
                                   static_cast<uint32>(PackageSectionKind::Exports), index + 1);
        }

        (void)leases.TryPushBack(Move(lease.Value()));
        // 선언 subobject의 기준은 타입의 기본값이 아니라 소유 클래스가 정한 값이다. Outer는 언제나
        // 앞 export라 그 lease가 이미 있다.
        const PackageExportEntry& entry = contents_.exports[index];
        const bool declared = entry.subobjectId != Guid{};
        const usize from = declared ? entry.outerIndex - 1 : index;
        // 저장 뒤에 바뀐 기본값은 저장 당시의 값이 아니다. 그 참조를 더하면 옳은 파일이 어긋난다.
        if (DefaultsAreStale(contents_, contents_.exports[from].type)) {
            continue;
        }

        auto defaults =
            declared ? DeclaredDefaults(leases[from], entry) : RecordDefaults(leases[from]);
        if (!defaults) {
            return FailAsset<void>(failure, AssetDiagnosticCode::None, defaults.Error(), asset);
        }

        if (defaults.Value() != nullptr) {
            exportSoft_[index] = defaults.Value()->SoftReferences(configuration);
            any = any || !exportSoft_[index].IsEmpty();
        }
    }

    if (any) {
        hooks_.TrackPresent();
    }

    return Result<void>::Success();
}

bool PackageLoadState::PresentCovers(uint32 node, Span<const Guid> fieldIds) const noexcept {
    for (usize at = 0; at < hooks_.presentObjects.Size(); ++at) {
        if (hooks_.presentObjects[at] != node || hooks_.presentLengths[at] > fieldIds.Size()) {
            continue;
        }

        bool prefix = true;
        for (uint32 step = 0; prefix && step < hooks_.presentLengths[at]; ++step) {
            prefix = hooks_.presentIds[hooks_.presentStarts[at] + step] == fieldIds[step];
        }

        if (prefix) {
            return true;
        }
    }

    return false;
}

Result<void> PackageLoadState::CrossCheck(AssetDiagnostic* failure,
                                          const TypeLease& representativeType) noexcept {
    const AssetId asset = contents_.header.assetId;
    auto corrupt = [&](PackageSectionKind section, uint64 detail) noexcept {
        return FailAsset<void>(failure, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData,
                               asset, static_cast<uint32>(section), detail);
    };

    // export 1(대표 에셋)은 Asset 파생이어야 한다(Prepare가 잡은 lease로 판정한다).
    if (!representativeType.IsA(GeneratedType<Asset>::Id())) {
        return corrupt(PackageSectionKind::Exports, 1);
    }

    // 노드 저장 버전 = Summary 타입 표 버전(에디터의 더 새 버전은 읽기 전용으로 이미 통과). 타입
    // 표는 TypeId 순이고 export 타입 집합과 같으므로(ReadPackage) 하한 탐색이 그 행을 찾는다.
    const Array<PackageTypeVersion>& types = contents_.summary.types;
    for (usize node = 0; node < contents_.exports.Size(); ++node) {
        // Validate가 성공했으면 모든 노드에 저장 버전이 있다.
        auto stored = stage_.StoredVersion(node);
        ROCKS_ASSERT(stored.IsOk());

        usize low = 0;
        usize high = types.Size() - 1;
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (GuidLess(types[middle].type, contents_.exports[node].type)) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        if (types[low].version != stored.Value()) {
            return corrupt(PackageSectionKind::Summary, node);
        }
    }

    // BulkDataRef ↔ BulkIndex, 그리고 모든 entry가 어떤 ref에 쓰인다(AS 5.7절 14 — 읽기 전용 열기는
    // 모르는 필드 안의 ref를 보지 못하므로 쓰임 검사를 하지 않는다).
    Array<bool> referenced(allocator_);
    if (auto resized = referenced.TryResize(contents_.bulkEntries.Size()); !resized) {
        return FailAsset<void>(failure, AssetDiagnosticCode::None, resized.Error(), asset);
    }

    for (const detail::PackageLoadHooks::BulkUse& use : hooks_.bulkUses) {
        // 저장하지 않은 bulk id(최상위 bit)는 파일에 있을 수 없다(AS 7.1절 15).
        if ((use.bulkId & UnsavedBulkIdBit) != 0 || use.bulkId > contents_.bulkEntries.Size()) {
            return corrupt(PackageSectionKind::BulkIndex, use.bulkId);
        }

        const PackageBulkEntry& entry = contents_.bulkEntries[use.bulkId - 1];
        if (entry.rawBytes != use.rawBytes || !(entry.hash == use.hash)) {
            return corrupt(PackageSectionKind::BulkIndex, use.bulkId);
        }

        referenced[use.bulkId - 1] = true;
    }

    for (usize index = 0; !readOnly_ && index < referenced.Size(); ++index) {
        if (!referenced[index]) {
            return corrupt(PackageSectionKind::BulkIndex, index + 1);
        }
    }

    // Dependencies ↔ 디코딩 결과(writer와 같은 합성 규칙).
    const Span<const GraphExternalUse> externals = stage_.ExternalUses();
    usize recordSoft = 0;
    for (const Span<const ClassDefaultsSoftReference>& references : exportSoft_) {
        recordSoft += references.Size();
    }

    Array<DependencyUse> uses(allocator_);
    if (auto reserved = uses.TryReserve(externals.Size() + hooks_.softUses.Size() + recordSoft);
        !reserved) {
        return FailAsset<void>(failure, AssetDiagnosticCode::None, reserved.Error(), asset);
    }

    for (usize index = 0; index < externals.Size(); ++index) {
        if (externals[index].occurrences == 0) {
            continue;
        }

        DependencyUse use;
        use.asset = contents_.imports[index].asset;
        use.hard = true;
        use.editorOnly = (externals[index].commonFlags & EditorOnlyFlag) != 0;
        use.required = externals[index].required;
        (void)uses.TryPushBack(use);
    }

    for (const detail::PackageLoadHooks::SoftUse& soft : hooks_.softUses) {
        DependencyUse use;
        use.asset = soft.asset;
        use.hard = false;
        use.editorOnly = soft.editorOnly;
        use.required = soft.required;
        (void)uses.TryPushBack(use);
    }

    // 기준 적용 결과(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.27절 c-D3): 파일에 없어
    // 디코딩하지 않은 기준 값의 Soft 참조다 — 저장은 encode 뒤 생략하므로 그 참조도 Dependencies에
    // 있다. 파일 값(present 경로)이 덮은 것은 위 디코딩 결과가 이미 담았다.
    for (usize node = 0; node < exportSoft_.Size(); ++node) {
        for (const ClassDefaultsSoftReference& reference : exportSoft_[node]) {
            if (PresentCovers(static_cast<uint32>(node), reference.FieldIds())) {
                continue;
            }

            DependencyUse use;
            use.asset = reference.asset;
            use.hard = false;
            use.editorOnly = (reference.effectiveFlags & EditorOnlyFlag) != 0;
            use.required = (reference.effectiveFlags & RequiredFlag) != 0;
            (void)uses.TryPushBack(use);
        }
    }

    Array<PackageDependencyEntry> decoded(allocator_);
    if (auto merged = MergeDependencyUses(allocator_, uses.View(), asset, decoded); !merged) {
        return FailAsset<void>(failure, AssetDiagnosticCode::None, merged.Error(), asset);
    }

    decoded.Sort(DependencyLess);
    const bool staleDefaults =
        !contents_.changedDefaults.IsEmpty() || !contents_.unavailableDefaults.IsEmpty();
    // 파일의 Hard·Soft·EditorOnly 항목만 비교한다(Build·ImportOwner는 대조하지 않는다 —
    // ImportOwner의 ImportRecord 대조는 A2).
    usize cursor = 0;
    for (const PackageDependencyEntry& entry : contents_.dependencies) {
        if (entry.kind == PackageDependencyKind::Build ||
            entry.kind == PackageDependencyKind::ImportOwner) {
            continue;
        }

        // 상주 의존은 값에 없다(reader가 쿠킹 Hard인지 보았다). 값이 가리키는 에셋을 상주로 적은
        // 파일이면 그 값의 행이 없으므로 아래에서 손상이다.
        if (readOnly_ || staleDefaults || entry.resident) {
            continue;
        }

        if (cursor >= decoded.Size() || !(decoded[cursor].asset == entry.asset) ||
            decoded[cursor].kind != entry.kind || decoded[cursor].required != entry.required) {
            return corrupt(PackageSectionKind::Dependencies, cursor);
        }

        ++cursor;
    }

    const Array<PackageDependencyEntry>& dependencies = contents_.dependencies;
    if (staleDefaults) {
        usize at = 0;
        if (!CoversDecodedWithStaleDefaults(dependencies.View(), decoded.View(), readOnly_, at)) {
            return corrupt(PackageSectionKind::Dependencies, at);
        }
    } else if (readOnly_) {
        // 읽기 전용: 디코딩 결과 ⊆ Dependencies((asset, kind) 기준 — 둘 다 그 순서로 정렬되어
        // 있다).
        usize have = 0;
        for (const PackageDependencyEntry& want : decoded) {
            while (have < dependencies.Size() && DependencyLess(dependencies[have], want)) {
                ++have;
            }

            if (have == dependencies.Size() || DependencyLess(want, dependencies[have])) {
                return corrupt(PackageSectionKind::Dependencies, have);
            }
        }
    } else if (cursor != decoded.Size()) {
        return corrupt(PackageSectionKind::Dependencies, cursor);
    }

    // 모든 import 에셋은 Hard 또는 EditorOnly 의존이다(outer import만 있는 에셋 포함). Hard면 그
    // 에셋의 대표 에셋 import(빈 이름 — 그 에셋의 첫 항목)의 타입이 expectedType과 같고, 로드는
    // 대상 대표 에셋의 실제 타입을 expectedType과 대조한다(hardTypes_ — AS 5.7절 14). import와
    // 의존이 모두 에셋 순이라 함께 한 번 훑는다.
    usize dependency = 0;
    for (usize index = 0; index < contents_.imports.Size(); ++index) {
        const PackageImportEntry& entry = contents_.imports[index];
        hardTypes_[index] = TypeId{};
        if (index > 0 && contents_.imports[index - 1].asset == entry.asset) {
            continue;
        }

        while (dependency < dependencies.Size() &&
               GuidLess(dependencies[dependency].asset.value, entry.asset.value)) {
            ++dependency;
        }

        bool found = false;
        for (usize scan = dependency;
             scan < dependencies.Size() && dependencies[scan].asset == entry.asset; ++scan) {
            const PackageDependencyKind kind = dependencies[scan].kind;
            if (kind == PackageDependencyKind::Hard) {
                hardTypes_[index] = dependencies[scan].expectedType;
                found = true;
            } else if (kind == PackageDependencyKind::EditorOnly) {
                found = true;
            }
        }

        if (!found) {
            return corrupt(PackageSectionKind::ObjectImports, index);
        }

        if (entry.name.ByteCount() == 0 && !(hardTypes_[index] == TypeId{}) &&
            !(entry.type == hardTypes_[index])) {
            return corrupt(PackageSectionKind::Dependencies, index);
        }
    }

    // 모든 import는 Objects가 가리키거나 뒤 import의 outer다(AS 5.7절 15 — writer는 쓰이는 대상과
    // 그 Outer 사슬만 쓴다). 읽기 전용 열기는 모르는 필드 안의 참조를 보지 못하므로 보지 않는다.
    if (!readOnly_) {
        Array<bool> outer(allocator_);
        if (auto resized = outer.TryResize(contents_.imports.Size()); !resized) {
            return FailAsset<void>(failure, AssetDiagnosticCode::None, resized.Error(), asset);
        }

        for (const PackageImportEntry& entry : contents_.imports) {
            if (entry.outerImportIndex != 0) {
                outer[entry.outerImportIndex - 1] = true;
            }
        }

        for (usize index = 0; index < contents_.imports.Size(); ++index) {
            if (externals[index].occurrences == 0 && !outer[index]) {
                return corrupt(PackageSectionKind::ObjectImports, index);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> InstantiatePackages(ConstructionContext& transaction,
                                 Span<PackageLoadState* const> packages,
                                 PackageImportResolver* resolver, Span<ObjectHandle> outPackages,
                                 AssetDiagnostic* failure) noexcept {
    PackageInstantiateOptions options;
    options.resolver = resolver;
    return InstantiatePackages(transaction, packages, options, outPackages, failure);
}

Result<void> InstantiatePackages(ConstructionContext& transaction,
                                 Span<PackageLoadState* const> packages,
                                 const PackageInstantiateOptions& options,
                                 Span<ObjectHandle> outPackages,
                                 AssetDiagnostic* failure) noexcept {
    PackageImportResolver* const resolver = options.resolver;
    const bool nullMissing = options.imports == PackageImportPolicy::NullMissing;
    // 패키지는 패키지 정책 Registry(packageNativeType = Package)에만 로드한다(AS 5.7절 19) — 정책
    // 없는 Registry는 소속 규칙·강한 Outer 간선이 없어 패키지 객체 그래프를 담지 못한다.
    if (packages.IsEmpty() || outPackages.Size() != packages.Size() ||
        transaction.Registry().Policy().packageNativeType != NativeTypeKey<Package>() ||
        (nullMissing && options.unresolved == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < packages.Size(); ++index) {
        if (packages[index] == nullptr || !packages[index]->IsPrepared() ||
            packages[index]->instantiated_ ||
            &packages[index]->registry_ != &transaction.Registry()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // Defer 상태의 bulk는 저장소만 읽을 수 있다 — 저장소 없이 만들면 bulk 없는 패키지가 된다.
        const PackageLoadState& state = *packages[index];
        if (state.options_.bulk == PackageBulkMode::Defer &&
            !state.contents_.bulkEntries.IsEmpty() && state.bulkStore_.Get() == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < index; ++other) {
            if (packages[other]->Id() == packages[index]->Id()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    // 상태마다 한 번이다(성공·실패 모두 — 그래프 Stage는 단계를 다시 하지 않는다).
    for (PackageLoadState* state : packages) {
        state->instantiated_ = true;
    }

    // allocate-all: Package와 그래프 노드.
    for (usize index = 0; index < packages.Size(); ++index) {
        PackageLoadState& state = *packages[index];
        auto package = transaction.Create<Package>(GeneratedType<Package>::Id());
        if (!package) {
            return ClassifyGraphFailure<void>(failure, package.Error(), state.Id());
        }

        outPackages[index] = package.Value();
        if (auto created = state.stage_.CreateObjects(transaction, package.Value()); !created) {
            return ClassifyGraphFailure<void>(failure, created.Error(), state.Id());
        }
    }

    // fixup: import 해석 → 적용.
    for (usize index = 0; index < packages.Size(); ++index) {
        PackageLoadState& state = *packages[index];
        const Span<const PackageImportEntry> imports = state.contents_.imports.View();
        const bool wantsSites = nullMissing && options.unresolvedSites != nullptr;
        const usize firstRecord = nullMissing ? options.unresolved->Size() : 0;
        state.hooks_.collectDropped = wantsSites;
        Array<ObjectHandle> targets(state.allocator_);
        if (auto reserved = targets.TryReserve(imports.Size()); !reserved) {
            return FailAsset<void>(failure, AssetDiagnosticCode::None, reserved.Error(),
                                   state.Id());
        }

        // import는 에셋 순이고 같은 에셋 안은 outer가 앞에 있다(AS 5.2절): 에셋마다 패키지를 한 번
        // 찾고, outer import 0은 대표 에셋 아래 이름으로, 아니면 앞서 푼 outer 아래 이름 하나로
        // 푼다(경로 전체를 다시 걷지 않는다 — AS 5.7절 13). NullMissing 정책은 누락·형식이 맞지
        // 않는 import를 null로 두고 미해결 목록에 적는다(그 참조는 ApplyFields가 null로 쓴다 — AS
        // 7.1절 15). 에셋 전체가 풀리지 않으면 그 에셋의 import를 모두 null로 둔다.
        ObjectHandle package{};
        // 실제로 찾을 에셋이다(resolver가 언어별 판으로 바꾼다 — PackageImportResolver::
        // RedirectImport). 이어진 import를 에셋 하나로 묶는 판정은 import 표의 id 그대로 한다
        // (hardTypes_가 그 묶음의 첫 import에 있다).
        AssetId importAsset{};
        bool assetUnresolved = false;
        for (usize position = 0; position < imports.Size(); ++position) {
            const PackageImportEntry& entry = imports[position];
            const uint32 section = static_cast<uint32>(PackageSectionKind::ObjectImports);
            // 미해결 import를 적는다(정책이 Strict면 그 진단으로 실패한다).
            auto unresolved = [&](AssetDiagnosticCode code, ErrorCode error,
                                  uint32 diagnosticSection) noexcept -> Result<void> {
                if (!nullMissing) {
                    return FailAsset<void>(failure, code, error, state.Id(), diagnosticSection,
                                           position, importAsset);
                }

                PackageUnresolvedImport record;
                record.package = state.Id();
                record.target = importAsset;
                record.import = static_cast<uint32>(position);
                record.type = entry.type;
                record.code = code;
                record.error = error;
                if (auto pushed = options.unresolved->TryPushBack(record); !pushed) {
                    return FailAsset<void>(failure, AssetDiagnosticCode::None, pushed.Error(),
                                           state.Id());
                }

                return Result<void>::Success();
            };

            if (position == 0 || !(imports[position - 1].asset == entry.asset)) {
                package = ObjectHandle{};
                assetUnresolved = false;
                importAsset =
                    resolver != nullptr ? resolver->RedirectImport(entry.asset) : entry.asset;
                for (usize other = 0; other < packages.Size(); ++other) {
                    if (packages[other]->Id() == importAsset) {
                        package = outPackages[other];
                    }
                }

                if (package.IsNull()) {
                    auto found = resolver != nullptr
                                     ? resolver->FindPackage(importAsset)
                                     : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
                    if (!found && found.Error() != ErrorCode::NotFound) {
                        return FailAsset<void>(failure, AssetDiagnosticCode::None, found.Error(),
                                               state.Id(), section, position, importAsset);
                    }

                    if (!found) {
                        if (auto noted = unresolved(AssetDiagnosticCode::MissingDependency,
                                                    found.Error(), section);
                            !noted) {
                            return noted;
                        }

                        assetUnresolved = true;
                    } else {
                        // resolver가 준 handle은 이 에셋의 Package여야 한다(다른 에셋·Package가
                        // 아닌 객체·회수된 handle을 조용히 잇지 않는다 — AS 5.7절 16).
                        if (auto checked =
                                CheckResolvedPackage(transaction, found.Value(), importAsset);
                            !checked) {
                            return FailAsset<void>(failure, AssetDiagnosticCode::None,
                                                   checked.Error(), state.Id(), section, position,
                                                   importAsset);
                        }

                        package = found.Value();
                    }
                }

                // Hard 의존이면 대상 대표 에셋의 실제 타입이 저장 때 타입(expectedType)의 파생이다.
                const TypeId expected = state.hardTypes_[position];
                if (!assetUnresolved && !(expected == TypeId{})) {
                    // package는 검증한 공개 Package다. 빈 이름 조회는 이름 검사·키 할당이
                    // 없어 실패는 대표 에셋이 없을 때(NotFound)뿐이다.
                    auto representative = transaction.FindObject(package, StringView());
                    if (!representative) {
                        ROCKS_ASSERT(representative.Error() == ErrorCode::NotFound);
                        if (auto noted = unresolved(AssetDiagnosticCode::MissingDependency,
                                                    representative.Error(), section);
                            !noted) {
                            return noted;
                        }

                        assetUnresolved = true;
                    } else {
                        // 타입 조회 실패는 진단 None으로 그대로 돌려주고(조회 계약상 가능한
                        // 실패를 단언하지 않는다 — AS 5.7절 19), 파생 판정은 그 lease로 한다.
                        auto type = transaction.AcquireType(representative.Value());
                        if (!type) {
                            return FailAsset<void>(failure, AssetDiagnosticCode::None, type.Error(),
                                                   state.Id(), section, position, importAsset);
                        }

                        if (!type.Value().IsA(expected)) {
                            if (auto noted = unresolved(
                                    AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch,
                                    static_cast<uint32>(PackageSectionKind::Dependencies));
                                !noted) {
                                return noted;
                            }

                            assetUnresolved = true;
                        }
                    }
                }
            }

            // 에셋이 풀리지 않았거나 outer import가 미해결이면 이 import도 미해결이다(에셋 단위
            // 미해결은 그 에셋의 첫 import에 한 번 적었다).
            const bool outerUnresolved =
                entry.outerImportIndex != 0 && targets[entry.outerImportIndex - 1].IsNull();
            if (assetUnresolved || outerUnresolved) {
                if (!assetUnresolved) {
                    if (auto noted = unresolved(AssetDiagnosticCode::MissingDependency,
                                                ErrorCode::NotFound, section);
                        !noted) {
                        return noted;
                    }
                }

                (void)targets.TryPushBack(ObjectHandle{});
                continue;
            }

            auto target =
                entry.outerImportIndex == 0
                    ? transaction.FindObject(package, entry.name)
                    : transaction.FindChild(targets[entry.outerImportIndex - 1], entry.name);
            if (!target && target.Error() != ErrorCode::NotFound) {
                return FailAsset<void>(failure, AssetDiagnosticCode::None, target.Error(),
                                       state.Id(), section, position, importAsset);
            }

            if (!target) {
                if (auto noted =
                        unresolved(AssetDiagnosticCode::MissingDependency, target.Error(), section);
                    !noted) {
                    return noted;
                }

                (void)targets.TryPushBack(ObjectHandle{});
                continue;
            }

            // 대표 에셋과 같이 타입 조회 실패는 진단 None으로 그대로 돌려준다(AS 5.7절 19).
            auto type = transaction.AcquireType(target.Value());
            if (!type) {
                return FailAsset<void>(failure, AssetDiagnosticCode::None, type.Error(), state.Id(),
                                       section, position, importAsset);
            }

            if (!type.Value().IsA(entry.type)) {
                if (auto noted = unresolved(AssetDiagnosticCode::TypeMismatch,
                                            ErrorCode::TypeMismatch, section);
                    !noted) {
                    return noted;
                }

                (void)targets.TryPushBack(ObjectHandle{});
                continue;
            }

            (void)targets.TryPushBack(target.Value());
        }

        if (auto applied = state.stage_.ApplyFields(transaction, targets.View()); !applied) {
            if (applied.Error() == ErrorCode::TypeMismatch) {
                return FailAsset<void>(failure, AssetDiagnosticCode::TypeMismatch, applied.Error(),
                                       state.Id(), static_cast<uint32>(PackageSectionKind::Objects),
                                       0);
            }

            return ClassifyGraphFailure<void>(failure, applied.Error(), state.Id());
        }

        if (wantsSites) {
            const Span<const PackageUnresolvedImport> records(
                options.unresolved->Data() + firstRecord, options.unresolved->Size() - firstRecord);
            if (auto noted = AppendUnresolvedSites(state.hooks_, state.Id(), state.stage_.Nodes(),
                                                   records, *options.unresolvedSites);
                !noted) {
                return FailAsset<void>(failure, AssetDiagnosticCode::None, noted.Error(),
                                       state.Id());
            }
        }
    }

    for (usize index = 0; index < packages.Size(); ++index) {
        PackageLoadState& state = *packages[index];
        if (auto checked = state.stage_.CheckRequired(transaction); !checked) {
            return ClassifyGraphFailure<void>(failure, checked.Error(), state.Id());
        }
    }

    // prepare: Package 정체성·bulk, 대표 에셋 id(Commit 전 — AS 6.1절).
    for (usize index = 0; index < packages.Size(); ++index) {
        PackageLoadState& state = *packages[index];
        // 이 트랜잭션이 만든 객체다(Required 검사 표시는 CheckRequired가 끝내며 걷었다).
        auto package = transaction.GetForWrite<Package>(outPackages[index]);
        ROCKS_ASSERT(package.IsOk());

        detail::PackageAccess::SetPackage(*package.Value(), state.Id(), state.contents_.header.kind,
                                          Move(state.bulkBytes_), Move(state.bulkSlots_));
        if (state.bulkStore_.Get() != nullptr) {
            detail::PackageAccess::SetBulkStore(*package.Value(), Move(state.bulkStore_));
        }

        if (state.sidecar_.Get() != nullptr) {
            detail::PackageAccess::SetSidecar(*package.Value(), Move(state.sidecar_));
        }

        if (state.optionalSidecar_.Get() != nullptr) {
            detail::PackageAccess::SetOptionalSidecar(
                *package.Value(), Move(state.optionalSidecar_), state.optionalPayload_);
        }
        auto representative = transaction.GetForWrite<Asset>(state.stage_.Nodes()[0]);
        ROCKS_ASSERT(representative.IsOk());

        detail::PackageAccess::SetAssetId(*representative.Value(), state.Id());
    }

    return Result<void>::Success();
}

} // namespace rocks
