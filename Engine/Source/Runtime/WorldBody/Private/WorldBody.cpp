#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/DuplicatedTextId.h>
#include <AssetRuntime/PerPlatformResolver.h>
#include <Compression/Compression.h>
#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <Serialization/Record.h>
#include <WorldBody/WorldBody.h>

// World 값 본문의 표 만들기·인코딩·해석이다(Docs/Design/Prefab 11.2절, Docs/Design/LevelPackage
// 02-PackageFormat.ko.md 2.5절, 03-SaveLoad.ko.md 3.1절).
namespace rocks {

namespace {

constexpr LogCategory LogWorldBody{"WorldBody"};

// Guid 정렬 키(high, low)다.
bool BodyGuidLess(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

bool SubobjectLess(const WorldBodySubobject& left, const WorldBodySubobject& right) noexcept {
    return left.owner != right.owner ? BodyGuidLess(left.owner, right.owner)
                                     : BodyGuidLess(left.subobject, right.subobject);
}

// lease 클래스의 configuration 구성 기본값 지문이다(레코드 없는 타입은 0).
Result<ContentHash> TypeFingerprint(const TypeLease& lease,
                                    ClassDefaultsConfiguration configuration,
                                    Allocator& allocator) noexcept {
    auto status = ClassifyClassDefaults(lease, allocator);
    if (!status) {
        return Result<ContentHash>::Failure(status.Error());
    }

    switch (status.Value().availability) {
    case ClassDefaultsAvailability::Present:
        return Result<ContentHash>::Success(status.Value().defaults->Fingerprint(configuration));
    case ClassDefaultsAvailability::WithoutRecord:
        return Result<ContentHash>::Success(ContentHash{});
    case ClassDefaultsAvailability::Failed:
        break;
    }

    const ErrorCode error = status.Value().diagnostic.error;
    return Result<ContentHash>::Failure(error != ErrorCode::None ? error
                                                                 : ErrorCode::InvalidArgument);
}

// 소유 클래스의 선언 subobject 표에 id가 있는지다.
bool DeclaresSubobject(const TypeLease& owner, const Guid& id) noexcept {
    for (const auto& entry : owner.Schema().subobjects) {
        if (entry.id == id) {
            return true;
        }
    }

    return false;
}

// 선언 subobject 하나의 등록 지문이다(WorldTypeFingerprint::subobjects의 원소).
ContentHash DeclaredSubobjectFingerprint(const Guid& id, const ContentHash& defaults) noexcept {
    ContentHasher hasher;
    hasher.Update(GuidBytes(id).View());
    hasher.Update(Span<const uint8>(defaults.bytes, sizeof(defaults.bytes)));
    return hasher.Finish();
}

// 로그에 쓰는 타입 이름이다(등록되지 않았거나 이름이 없으면 빈 문자열).
StringView RegisteredTypeName(const TypeLease& lease) noexcept {
    const Span<const char> name = lease.Schema().name;
    return StringView(name.Data(), name.Size());
}

// 소유 클래스 lease의 subobject(id) 기본값 지문이다. 소유 클래스가 그 subobject를 선언하지 않으면
// CorruptData, 기본값 레코드를 만들 수 없는 소유 클래스(추상·불완전 배치 등 — 그 노드는 전부
// 저장한다)는 0이다.
Result<ContentHash> SubobjectFingerprint(const TypeLease& owner, const Guid& id,
                                         ClassDefaultsConfiguration configuration,
                                         Allocator& allocator) noexcept {
    const auto& table = owner.Schema().subobjects;
    usize index = table.Size();
    for (usize candidate = 0; candidate < table.Size(); ++candidate) {
        if (table[candidate].id == id) {
            index = candidate;
            break;
        }
    }

    if (index == table.Size()) {
        return Result<ContentHash>::Failure(ErrorCode::CorruptData);
    }

    ClassDefaultsDiagnostic diagnostic;
    auto entries = AcquireSubobjectDefaults(owner, allocator, &diagnostic);
    if (!entries) {
        if (entries.Error() == ErrorCode::Unsupported) {
            return Result<ContentHash>::Success(ContentHash{});
        }

        return Result<ContentHash>::Failure(entries.Error());
    }

    if (index >= entries.Value().Size()) {
        return Result<ContentHash>::Failure(ErrorCode::CorruptData);
    }

    return Result<ContentHash>::Success(entries.Value()[index].Fingerprint(configuration));
}

void SetDiagnostic(AssetDiagnosticCode* out, AssetDiagnosticCode code) noexcept {
    if (out != nullptr) {
        *out = code;
    }
}

// graph Validate가 낸 byte 손상(InvalidArgument, byte에서 읽은 값의 수치 넘침 Overflow,
// CorruptData)을 CorruptData로 바꾼다.
ErrorCode BodyError(ErrorCode error) noexcept {
    return error == ErrorCode::InvalidArgument || error == ErrorCode::Overflow
               ? ErrorCode::CorruptData
               : error;
}

// 본문 인코딩의 graph hook이다: Soft 값 쓰임을 모으고 rewrite로 바꾸며, 복제면 에셋 문구 id를
// 사본 id에서 파생한다(rewrite.textCopy — textIds가 있으면 그 id만). 그 밖의 모든 호출은 호출자
// hook(없으면 기본 동작)으로 넘긴다.
class EncodeHooks final : public FieldCodecHooks {
public:
    EncodeHooks(Allocator& allocator, WorldBodyRewrite rewrite, FieldCodecHooks* user) noexcept
        : allocator_(allocator), rewrite_(rewrite), user_(user), uses_(allocator),
          classes_(allocator), platform_(allocator) {
    }

    // 쿠킹 대상 프로파일이다(WorldBodyEncodeOptions::profileId). 오류는
    // PerPlatformResolver::Begin과 같다.
    Result<void> SetProfile(const NamePool* names, StringView profileId) noexcept {
        return platform_.Begin(names, profileId);
    }

    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        return user_ != nullptr ? user_->Report(diagnostic) : Result<void>::Success();
    }

    Result<void> NotePresent(const PresentInfo& info) noexcept override {
        return user_ != nullptr ? user_->NotePresent(info) : Result<void>::Success();
    }

    bool WantsPresent() const noexcept override {
        return user_ != nullptr && user_->WantsPresent();
    }

    Result<AssetId> SubstituteSoftReference(const SoftReferenceInfo& info) noexcept override {
        return Result<AssetId>::Success(RemapPackageAssetId(rewrite_.table, info.asset));
    }

    Result<Guid> SubstituteTextId(Guid id) noexcept override {
        if (!rewrite_.textCopy.IsNull()) {
            return Result<Guid>::Success(
                DeriveChosenTextId(rewrite_.textCopy, rewrite_.textIds, id));
        }

        return user_ != nullptr ? user_->SubstituteTextId(id) : Result<Guid>::Success(id);
    }

    Result<void> CollectSoftReference(const SoftReferenceInfo& info) noexcept override {
        WorldBodySoftUse use(allocator_);
        if (auto assigned = use.value.TryAssign(info.asset, info.objectPath); !assigned) {
            return assigned;
        }

        const bool editorOnly = HasFlag(info.effectiveFlags, FieldFlags::EditorOnly);
        const bool lazy = HasFlag(info.effectiveFlags, FieldFlags::LazyLoad);
        use.editorOnly = editorOnly;
        use.lazy = !editorOnly && lazy;
        use.plain = !editorOnly && !lazy;
        use.required = HasFlag(info.effectiveFlags, FieldFlags::Required);
        if (auto pushed = uses_.TryPushBack(Move(use)); !pushed) {
            return pushed;
        }

        return user_ != nullptr ? user_->CollectSoftReference(info) : Result<void>::Success();
    }

    Result<void> NoteClassReference(TypeId type, uint32 effectiveFlags) noexcept override {
        if (!HasFlag(effectiveFlags, FieldFlags::EditorOnly)) {
            if (auto pushed = classes_.TryPushBack(type); !pushed) {
                return pushed;
            }
        }

        return user_ != nullptr ? user_->NoteClassReference(type, effectiveFlags)
                                : Result<void>::Success();
    }

    Span<const TypeId> ObservedStructs() noexcept override {
        return user_ != nullptr ? user_->ObservedStructs() : Span<const TypeId>();
    }

    Result<void> ObserveStruct(const FieldCodecFrame& frame, TypeId type, const void* nativeKey,
                               const void* value) noexcept override {
        return user_ != nullptr ? user_->ObserveStruct(frame, type, nativeKey, value)
                                : Result<void>::Success();
    }

    Result<const void*> SubstituteStruct(const FieldCodecFrame& frame, TypeId type,
                                         const void* nativeKey, const void* in) noexcept override {
        const void* value = in;
        if (user_ != nullptr) {
            auto replaced = user_->SubstituteStruct(frame, type, nativeKey, in);
            if (!replaced || replaced.Value() == nullptr) {
                return replaced;
            }

            value = replaced.Value();
        }

        return Result<const void*>::Success(platform_.Substitute(type, value));
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
        return user_ != nullptr ? user_->AdmitExternalReference(info)
                                : Result<ExternalAdmission>::Success(ExternalAdmission::Reject);
    }

    Array<WorldBodySoftUse>& Uses() noexcept {
        return uses_;
    }

    Array<TypeId>& Classes() noexcept {
        return classes_;
    }

private:
    Allocator& allocator_;
    WorldBodyRewrite rewrite_;
    FieldCodecHooks* user_;
    Array<WorldBodySoftUse> uses_;
    Array<TypeId> classes_;
    // 플랫폼별 값을 푸는 부품이다.
    PerPlatformResolver platform_;
};

bool SoftUseLess(const WorldBodySoftUse& left, const WorldBodySoftUse& right) noexcept {
    if (!(left.value.asset == right.value.asset)) {
        return BodyGuidLess(left.value.asset.value, right.value.asset.value);
    }

    return StringView::CompareBytes(left.value.objectPath.View(), right.value.objectPath.View()) <
           0;
}

} // namespace

Result<void> EncodeWorldBody(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                             const ObjectAccessContext& access, Span<const ObjectHandle> roots,
                             const WorldBodyEncodeOptions& options,
                             WorldBodyEncodeResult& out) noexcept {
    out.bytes.Clear();
    out.softUses.Clear();
    out.externals.Clear();
    out.nodes.Clear();
    // 고른 id 목록은 textCopy와 함께 목록 꼴로만 준다(Localization 7.3절 LZ5c3e2b1).
    if (!options.rewrite.textIds.IsEmpty() &&
        (options.rewrite.textCopy.IsNull() || !IsChosenTextIdList(options.rewrite.textIds))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool cooked = options.configuration == ClassDefaultsConfiguration::Cooked;
    if (!cooked && !options.profileId.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EncodeHooks hooks(allocator, options.rewrite, options.hooks);
    if (auto named = hooks.SetProfile(objects.Names(), options.profileId); !named) {
        return named;
    }

    ObjectGraphSaveOptions graph;
    graph.limits = options.limits;
    graph.hooks = &hooks;
    graph.externals = options.nodes == WorldBodyNodePolicy::Include ? GraphExternalPolicy::Include
                                                                    : GraphExternalPolicy::Admit;
    graph.weakExternals = options.weakExternals;
    graph.writeNodeTable = true;
    graph.packStructArrays = options.packStructArrays;
    graph.baseline = cooked ? GraphBaseline::Cooked : GraphBaseline::Editor;
    graph.policy.rejectMissingRequired = options.rejectMissingRequired;
    graph.unsaveable = options.unsaveable;
    graph.unsaveableTypeFlags |= options.unsaveableTypeFlags;
    if (cooked) {
        graph.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
    }

    auto saved = SaveObjectGraphSet(allocator, objects, access, roots, Move(graph));
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    out.bytes = saved.Value().TakeBytes();
    // 외부 참조 대상과 그 선언 타입이다(죽은 weak 대상은 빈 TypeId — 타입 없는 import).
    if (auto copied = out.externals.TryAppend(saved.Value().Externals()); !copied) {
        return copied;
    }

    if (auto copied = out.nodes.TryAppend(saved.Value().Nodes()); !copied) {
        return copied;
    }

    Array<TypeId> importTypes(allocator);
    if (auto reserved = importTypes.TryReserve(out.externals.Size()); !reserved) {
        return reserved;
    }

    for (const GraphExternal& external : out.externals) {
        (void)importTypes.TryPushBack(external.type);
    }

    if (auto described = DescribeWorldBody(allocator, objects, types, access, out.bytes.View(),
                                           options.configuration, options.limits, out.description,
                                           importTypes.View());
        !described) {
        return described;
    }

    // Soft 쓰임을 (asset, 경로)로 합친다.
    Array<WorldBodySoftUse>& uses = hooks.Uses();
    algo::Sort(uses.View(), &SoftUseLess);
    for (WorldBodySoftUse& use : uses) {
        if (!out.softUses.IsEmpty() && out.softUses[out.softUses.Size() - 1].value == use.value) {
            WorldBodySoftUse& merged = out.softUses[out.softUses.Size() - 1];
            merged.plain = merged.plain || use.plain;
            merged.lazy = merged.lazy || use.lazy;
            merged.editorOnly = merged.editorOnly || use.editorOnly;
            merged.required = merged.required || use.required;
            continue;
        }

        if (auto pushed = out.softUses.TryPushBack(Move(use)); !pushed) {
            return pushed;
        }
    }

    // 고른 클래스는 TypeId 순·중복 없음이다.
    Array<TypeId>& classes = hooks.Classes();
    algo::Sort(classes.View(), [](const TypeId& left, const TypeId& right) noexcept {
        return GuidLess(left, right);
    });
    for (const TypeId& type : classes) {
        if (!out.classUses.IsEmpty() && out.classUses[out.classUses.Size() - 1] == type) {
            continue;
        }

        if (auto pushed = out.classUses.TryPushBack(type); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> AddWorldBodyPlainSoftUses(Span<const SoftObjectRef<>> values,
                                       Array<WorldBodySoftUse>& uses) noexcept {
    Allocator& allocator = uses.GetAllocator();
    Array<WorldBodySoftUse> added(allocator);
    for (const SoftObjectRef<>& value : values) {
        if (value.IsNull()) {
            continue;
        }

        WorldBodySoftUse use(allocator);
        if (auto assigned = use.value.TryAssign(value); !assigned) {
            return assigned;
        }

        use.plain = true;
        if (auto pushed = added.TryPushBack(Move(use)); !pushed) {
            return pushed;
        }
    }

    algo::Sort(added.View(), &SoftUseLess);
    return MergeWorldBodySoftUses(added.View(), uses);
}

Result<void> MergeWorldBodySoftUses(Span<const WorldBodySoftUse> added,
                                    Array<WorldBodySoftUse>& uses) noexcept {
    if (added.IsEmpty()) {
        return Result<void>::Success();
    }

    // 새 배열에 합친다 — 실패하면 uses는 그대로다.
    Allocator& allocator = uses.GetAllocator();
    Array<WorldBodySoftUse> merged(allocator);
    if (auto reserved = merged.TryReserve(uses.Size() + added.Size()); !reserved) {
        return reserved;
    }

    usize left = 0;
    usize right = 0;
    while (left < uses.Size() || right < added.Size()) {
        const bool takeLeft =
            right == added.Size() || (left < uses.Size() && !SoftUseLess(added[right], uses[left]));
        const WorldBodySoftUse& next = takeLeft ? uses[left++] : added[right++];
        if (!merged.IsEmpty() && merged[merged.Size() - 1].value == next.value) {
            WorldBodySoftUse& last = merged[merged.Size() - 1];
            last.plain = last.plain || next.plain;
            last.lazy = last.lazy || next.lazy;
            last.editorOnly = last.editorOnly || next.editorOnly;
            last.required = last.required || next.required;
            continue;
        }

        WorldBodySoftUse copy(allocator);
        if (auto assigned = copy.value.TryAssign(next.value); !assigned) {
            return assigned;
        }

        copy.plain = next.plain;
        copy.lazy = next.lazy;
        copy.editorOnly = next.editorOnly;
        copy.required = next.required;
        (void)merged.TryPushBack(Move(copy));
    }

    uses = Move(merged);
    return Result<void>::Success();
}

Result<Span<const uint8>> DecodeWorldBodyBytes(WorldBodyCodec codec, uint64 rawBytes,
                                               usize maxRawBytes, Span<const uint8> stored,
                                               Array<uint8>& scratch) noexcept {
    using Out = Result<Span<const uint8>>;
    if (codec == WorldBodyCodec::None) {
        return rawBytes == 0 ? Out::Success(stored) : Out::Failure(ErrorCode::CorruptData);
    }

    if (codec != WorldBodyCodec::Zstd || rawBytes == 0 || rawBytes > maxRawBytes) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    scratch.Clear();
    auto restored =
        TryDecompressAppend(CompressionFormat::Zstd, stored, static_cast<usize>(rawBytes), scratch);
    if (!restored) {
        return Out::Failure(restored.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                       : ErrorCode::CorruptData);
    }

    if (scratch.Size() != rawBytes) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    return Out::Success(scratch.View());
}

Result<void> CompressWorldBodyBytes(Span<const uint8> raw, usize maxRawBytes,
                                    Array<uint8>& out) noexcept {
    out.Clear();
    if (raw.IsEmpty() || raw.Size() > maxRawBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto settings = CompressionSettings::TryDefault(CompressionFormat::Zstd);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    auto packed = TryCompressAppend(settings.Value(), raw, out);
    return packed ? Result<void>::Success() : Result<void>::Failure(packed.Error());
}

Result<void> WorldTypeFingerprints(Allocator& allocator, TypeRegistry& types, TypeId type,
                                   ClassDefaultsConfiguration configuration,
                                   WorldTypeFingerprint& out) noexcept {
    out.subobjects.Clear();
    auto lease = types.Acquire(type);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto fingerprint = TypeFingerprint(lease.Value(), configuration, allocator);
    if (!fingerprint) {
        return Result<void>::Failure(fingerprint.Error());
    }

    out.schemaVersion = lease.Value().Schema().version;
    out.classDefaults = fingerprint.Value();
    out.editorOnly = HasFlag(lease.Value().Schema().flags, TypeFlags::EditorOnly);
    const auto& declared = lease.Value().Schema().subobjects;
    if (declared.IsEmpty()) {
        return Result<void>::Success();
    }

    ClassDefaultsDiagnostic diagnostic;
    auto entries = AcquireSubobjectDefaults(lease.Value(), allocator, &diagnostic);
    if (!entries && entries.Error() != ErrorCode::Unsupported) {
        return Result<void>::Failure(entries.Error());
    }

    if (entries && entries.Value().Size() != declared.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = out.subobjects.TryReserve(declared.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < declared.Size(); ++index) {
        const ContentHash defaults =
            entries ? entries.Value()[index].Fingerprint(configuration) : ContentHash{};
        if (auto pushed = out.subobjects.TryPushBack(
                DeclaredSubobjectFingerprint(declared[index].id, defaults));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> DescribeWorldBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                               const ObjectAccessContext& access, Span<const uint8> bytes,
                               ClassDefaultsConfiguration configuration,
                               const ObjectGraphLimits& limits, WorldBodyDescription& out,
                               Span<const TypeId> importTypes) noexcept {
    out.types.Clear();
    out.subobjects.Clear();
    out.objectCount = 0;
    ObjectGraphLoadOptions options;
    options.limits = limits;
    if (configuration == ClassDefaultsConfiguration::Cooked) {
        options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
    }

    ObjectGraphStage stage(allocator, registry, types, access, options);
    ObjectGraphInput input;
    input.bytes = bytes;
    input.importTypes = importTypes;
    if (auto valid = stage.Validate(input); !valid) {
        return valid;
    }

    const usize count = stage.NodeCount();
    Array<GraphNodeSummary> nodes(allocator);
    if (auto reserved = nodes.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize node = 0; node < count; ++node) {
        auto summary = stage.NodeSummary(node);
        if (!summary) {
            return Result<void>::Failure(summary.Error());
        }

        (void)nodes.TryPushBack(summary.Value());
    }

    // 타입 행(TypeId 정렬, 같은 타입의 버전은 하나).
    for (const GraphNodeSummary& node : nodes) {
        usize at = 0;
        while (at < out.types.Size() && BodyGuidLess(out.types[at].type, node.type)) {
            ++at;
        }

        if (at < out.types.Size() && out.types[at].type == node.type) {
            if (out.types[at].schemaVersion != node.version) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            continue;
        }

        auto lease = types.Acquire(node.type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto fingerprint = TypeFingerprint(lease.Value(), configuration, allocator);
        if (!fingerprint) {
            return Result<void>::Failure(fingerprint.Error());
        }

        WorldBodyType row;
        row.type = node.type;
        row.schemaVersion = node.version;
        row.classDefaults = fingerprint.Value();
        if (auto inserted = out.types.TryInsert(row, at); !inserted) {
            return inserted;
        }
    }

    // 선언 subobject 행((owner, subobject) 정렬, 중복 없음).
    for (const GraphNodeSummary& node : nodes) {
        if (!node.declaredSubobject) {
            continue;
        }

        if (node.outer == 0 || node.outer > nodes.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        WorldBodySubobject row;
        row.owner = nodes[node.outer - 1].type;
        row.subobject = node.subobjectId;
        usize at = 0;
        while (at < out.subobjects.Size() && SubobjectLess(out.subobjects[at], row)) {
            ++at;
        }

        if (at < out.subobjects.Size() && out.subobjects[at].owner == row.owner &&
            out.subobjects[at].subobject == row.subobject) {
            continue;
        }

        auto owner = types.Acquire(row.owner);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        auto fingerprint =
            SubobjectFingerprint(owner.Value(), row.subobject, configuration, allocator);
        if (!fingerprint) {
            return Result<void>::Failure(fingerprint.Error());
        }

        row.defaults = fingerprint.Value();
        if (auto inserted = out.subobjects.TryInsert(row, at); !inserted) {
            return inserted;
        }
    }

    out.objectCount = static_cast<uint32>(count);
    return Result<void>::Success();
}

namespace {

void LogSkippedType(StringView label, const TypeId& type) noexcept {
    Log::Warning(LogWorldBody,
                 "{Label} node type {Type} is not registered; its objects are skipped and the body "
                 "opens without them",
                 label, type);
}

void LogUnregisteredType(StringView label, const TypeId& type) noexcept {
    Log::Error(LogWorldBody,
               "{Label} node type {Type} is not registered; the body cannot be opened until its "
               "module is loaded or its objects are removed",
               label, type);
}

} // namespace

Result<void> CheckWorldBodyTables(Allocator& allocator, TypeRegistry& types,
                                  const WorldBodyTables& tables,
                                  const WorldBodyTableOptions& options,
                                  WorldBodyTableCheck& out) noexcept {
    out.readOnly = false;
    out.changedDefaults.Clear();
    out.skippedTypes.Clear();
    out.vanished.Clear();
    out.unregisteredTypes.Clear();
    out.configuration = options.configuration;
    SetDiagnostic(options.diagnostic, AssetDiagnosticCode::None);
    auto corrupt = [&]() noexcept {
        SetDiagnostic(options.diagnostic, AssetDiagnosticCode::CorruptPackage);
        return Result<void>::Failure(ErrorCode::CorruptData);
    };
    auto unsupported = [&](AssetDiagnosticCode code) noexcept {
        SetDiagnostic(options.diagnostic, code);
        return Result<void>::Failure(ErrorCode::Unsupported);
    };
    const bool editor = options.configuration == ClassDefaultsConfiguration::Editor;

    // 표 정렬·중복.
    for (usize index = 1; index < tables.types.Size(); ++index) {
        if (!BodyGuidLess(tables.types[index - 1].type, tables.types[index].type)) {
            return corrupt();
        }
    }

    for (usize index = 1; index < tables.subobjects.Size(); ++index) {
        if (!SubobjectLess(tables.subobjects[index - 1], tables.subobjects[index])) {
            return corrupt();
        }
    }

    // 소유 클래스가 더는 선언하지 않는 행을 먼저 모은다(Docs/Design/Prefab/
    // 39-VanishedSubobjects.ko.md 16.46절). Component 클래스까지 지웠으면 타입 행도 등록되어 있지
    // 않으므로, 그런 행이 있으면 미등록 타입 판정을 노드를 보는 ValidateWorldBody로 미룬다.
    if (editor) {
        for (const WorldBodySubobject& row : tables.subobjects) {
            auto owner = types.Acquire(row.owner);
            if (!owner && owner.Error() == ErrorCode::NotFound) {
                continue;
            }

            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            if (!DeclaresSubobject(owner.Value(), row.subobject)) {
                if (auto noted = out.vanished.TryPushBack(row); !noted) {
                    return noted;
                }
            }
        }
    }

    const bool deferTypes = !out.vanished.IsEmpty();
    Array<TypeId>& changed = out.changedDefaults;
    auto noteChanged = [&](const TypeId& type) noexcept -> Result<void> {
        usize at = 0;
        while (at < changed.Size() && BodyGuidLess(changed[at], type)) {
            ++at;
        }

        if (at < changed.Size() && changed[at] == type) {
            return Result<void>::Success();
        }

        return changed.TryInsert(type, at);
    };

    for (const WorldBodyType& row : tables.types) {
        auto lease = types.Acquire(row.type);
        if (!lease && lease.Error() == ErrorCode::NotFound && options.skipUnknownTypes) {
            // 건너뛸 타입이다(지문 판정 밖 — 노드 수는 Validate가 센다, LP9).
            if (!deferTypes) {
                LogSkippedType(options.label, row.type);
            }

            if (auto noted = out.skippedTypes.TryPushBack(row.type); !noted) {
                return noted;
            }

            continue;
        }

        if (!lease && lease.Error() == ErrorCode::NotFound && deferTypes) {
            if (auto noted = out.unregisteredTypes.TryPushBack(row.type); !noted) {
                return noted;
            }

            continue;
        }

        if (!lease) {
            if (lease.Error() == ErrorCode::NotFound) {
                LogUnregisteredType(options.label, row.type);
            }

            return Result<void>::Failure(lease.Error());
        }

        const uint32 current = lease.Value().Schema().version;
        // 낮은 저장 버전은 Editor에서 그 타입의 등록 migrate가 있을 때만 받는다. graph 로드가
        // 노드마다 그 칸으로 올린다(Docs/Design/Prefab/27-Pf7g0ClassMigrate.ko.md G6). Cooked
        // 본문은 현재 버전으로 쿠킹되어야 한다(패키지 custom version과 같은 규칙).
        if (row.schemaVersion < current) {
            if (!editor) {
                Log::Error(LogWorldBody,
                           "{Label} type {Type} was saved at schema version {Saved} but this build "
                           "has version {Current}; a cooked body must be cooked at the current "
                           "schema version",
                           options.label, row.type, row.schemaVersion, current);
                return unsupported(AssetDiagnosticCode::UnsupportedVersion);
            }

            if (lease.Value().Ops().migrate == nullptr) {
                Log::Error(
                    LogWorldBody,
                    "{Label} type {Type} was saved at schema version {Saved} but the current "
                    "version is {Current}; the type declares no Migrate",
                    options.label, row.type, row.schemaVersion, current);
                return unsupported(AssetDiagnosticCode::UnsupportedVersion);
            }
        }

        if (row.schemaVersion > current) {
            if (!editor) {
                Log::Error(LogWorldBody,
                           "{Label} type {Type} was saved at schema version {Saved} but this build "
                           "has version {Current}; a cooked body cannot open a newer schema",
                           options.label, row.type, row.schemaVersion, current);
                return unsupported(AssetDiagnosticCode::UnsupportedVersion);
            }

            if (!options.allowNewerReadOnly) {
                return unsupported(AssetDiagnosticCode::NewerVersion);
            }

            out.readOnly = true;
        }

        auto fingerprint = TypeFingerprint(lease.Value(), options.configuration, allocator);
        if (!fingerprint) {
            return Result<void>::Failure(fingerprint.Error());
        }

        if (fingerprint.Value() != row.classDefaults) {
            if (!editor) {
                Log::Error(LogWorldBody,
                           "{Label} type {Type} class defaults differ from the ones the body was "
                           "cooked with; recook the body",
                           options.label, row.type);
                return unsupported(AssetDiagnosticCode::UnsupportedVersion);
            }

            if (auto noted = noteChanged(row.type); !noted) {
                return noted;
            }
        }
    }

    for (const WorldBodySubobject& row : tables.subobjects) {
        auto owner = types.Acquire(row.owner);
        if (!owner && owner.Error() == ErrorCode::NotFound &&
            (options.skipUnknownTypes || deferTypes)) {
            continue;
        }

        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (!DeclaresSubobject(owner.Value(), row.subobject)) {
            if (editor) {
                continue;
            }

            Log::Error(LogWorldBody,
                       "{Label} type {Type} no longer declares subobject {Subobject} that the body "
                       "was cooked with; recook the body",
                       options.label, row.owner, row.subobject);
            return unsupported(AssetDiagnosticCode::UnsupportedVersion);
        }

        auto fingerprint =
            SubobjectFingerprint(owner.Value(), row.subobject, options.configuration, allocator);
        if (!fingerprint) {
            if (fingerprint.Error() == ErrorCode::CorruptData) {
                return corrupt();
            }

            return Result<void>::Failure(fingerprint.Error());
        }

        if (fingerprint.Value() != row.defaults) {
            if (!editor) {
                Log::Error(LogWorldBody,
                           "{Label} type {Type} subobject defaults differ from the ones the body "
                           "was cooked with; recook the body",
                           options.label, row.owner);
                return unsupported(AssetDiagnosticCode::UnsupportedVersion);
            }

            if (auto noted = noteChanged(row.owner); !noted) {
                return noted;
            }
        }
    }

    for (const TypeId& type : changed) {
        Log::Warning(LogWorldBody,
                     "{Label} type {Type} has different class defaults than when it was saved; "
                     "values left at the defaults now read the new defaults",
                     options.label, type);
    }

    return Result<void>::Success();
}

namespace {

// 건너뛰기면 graph 옵션의 hooks를 건너뛰기 hook으로 바꾼다(호출자 hook은 그 hook이 넘긴다).
// 거부한 형이 바뀐 필드는 늘 note가 받는다(32.131절 c2-D9).
ObjectGraphLoadOptions WithSkipHooks(const ObjectGraphLoadOptions& options, FieldCodecHooks& skip,
                                     bool skipUnknownTypes, RetypedFieldNote& note) noexcept {
    ObjectGraphLoadOptions graph = options;
    graph.policy.rejectedRetype = &note;
    graph.skipUnknownNodeTypes = skipUnknownTypes;
    if (skipUnknownTypes ||
        options.policy.unknownStructType == UnknownStructTypePolicy::ReportAndClear) {
        graph.hooks = &skip;
    }

    return graph;
}

} // namespace

WorldBodyStage::WorldBodyStage(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                               const ObjectAccessContext& access, Span<const uint8> bytes,
                               const ObjectGraphLoadOptions& options, bool skipUnknownTypes,
                               StringView label) noexcept
    : allocator_(allocator), typeRegistry_(types), bytes_(bytes), label_(label),
      graph_(allocator, registry, types, access,
             WithSkipHooks(options, skipHooks_, skipUnknownTypes, retypedNote_)),
      types_(allocator), subobjects_(allocator), changedDefaults_(allocator),
      skippedTypes_(allocator), unregisteredTypes_(allocator), vanishedNodes_(allocator),
      vanishedNotices_(allocator), emptiedFields_(allocator) {
    skipHooks_.user = options.hooks;
    skipHooks_.stage = this;
}

// WorldBodyStage 내부 칸에 닿는 단계 함수들의 문이다.
struct WorldBodyAccess {
    static Result<UniquePtr<WorldBodyStage>>
    Begin(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
          const ObjectAccessContext& access, Span<const uint8> bytes, const WorldBodyTables& tables,
          const WorldBodyLoadOptions& options) noexcept {
        using Out = Result<UniquePtr<WorldBodyStage>>;
        WorldBodyTableOptions check;
        check.configuration = options.configuration;
        check.skipUnknownTypes = options.skipUnknownTypes;
        check.allowNewerReadOnly = options.hooks != nullptr;
        check.label = options.label;
        check.diagnostic = options.diagnostic;
        // 건너뛰는 필드 플래그가 EditorOnly 제외(Cooked)와 겹치면 호출자 오류다(graph Validate가
        // 같은 판정을 하지만 본문 손상으로 바뀌므로 Stage 전에 진단 없이 거부한다).
        const uint32 excluded = options.configuration != ClassDefaultsConfiguration::Editor
                                    ? static_cast<uint32>(FieldFlags::EditorOnly)
                                    : 0;
        SetDiagnostic(options.diagnostic, AssetDiagnosticCode::None);
        if ((options.skippedFlags & excluded) != 0) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        WorldBodyTableCheck judged(allocator);
        if (options.judged != nullptr) {
            // 앞선 판정을 그대로 쓴다(프리팹 원형 — 새 스키마 원형은 해석이 거부했다). 판정은
            // 구성에 묶이고 건너뛰기 없이 계산한 것이다.
            if (options.judged->readOnly ||
                options.judged->configuration != options.configuration ||
                options.skipUnknownTypes) {
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            if (auto copied =
                    judged.changedDefaults.TryAppend(options.judged->changedDefaults.View());
                !copied) {
                return Out::Failure(copied.Error());
            }

            if (auto copied =
                    judged.unregisteredTypes.TryAppend(options.judged->unregisteredTypes.View());
                !copied) {
                return Out::Failure(copied.Error());
            }
        } else if (auto checked = CheckWorldBodyTables(allocator, types, tables, check, judged);
                   !checked) {
            return Out::Failure(checked.Error());
        }

        ObjectGraphLoadOptions graph;
        graph.limits = options.limits;
        graph.keepUnresolvedEventBindings = options.keepUnresolvedEventBindings;
        graph.hooks = options.hooks;
        graph.policy.skippedFlags = options.skippedFlags;
        graph.policy.excludedFlags = excluded;
        graph.policy.retypedField = options.retypedField;
        graph.policy.unknownStructType = options.unknownStructType;
        graph.skipNodes = options.skipNodes;
        // 편집 읽기는 늘 사라진 선언 subobject를 건너뛴다(고르게 하면 빠지는 자리가 생긴다 —
        // Docs/Design/Prefab/39-VanishedSubobjects.ko.md 16.46.4절).
        graph.skipMissingSubobjects = options.configuration == ClassDefaultsConfiguration::Editor;
        graph.droppedReference = options.droppedReference;
        graph.droppedReferenceUser = options.droppedReferenceUser;

        if (judged.readOnly) {
            graph.policy.newerVersion = NewerVersionPolicy::LoadNewerSkippingUnknown;
        }

        auto stage =
            UniquePtr<WorldBodyStage>::TryMake(allocator, allocator, registry, types, access, bytes,
                                               graph, options.skipUnknownTypes, options.label);
        if (!stage) {
            return Out::Failure(stage.Error());
        }

        WorldBodyStage& made = *stage.Value();
        if (auto copied = made.types_.TryAppend(tables.types); !copied) {
            return Out::Failure(copied.Error());
        }

        if (auto copied = made.subobjects_.TryAppend(tables.subobjects); !copied) {
            return Out::Failure(copied.Error());
        }

        made.changedDefaults_ = Move(judged.changedDefaults);
        made.deferredTypeNotice_ = !judged.vanished.IsEmpty();
        made.skippedTypes_ = Move(judged.skippedTypes);
        made.unregisteredTypes_ = Move(judged.unregisteredTypes);
        made.readOnly_ = judged.readOnly;
        made.diagnostic_ = options.diagnostic;
        made.afterApply_ = options.afterApply;
        made.afterApplyUser_ = options.afterApplyUser;
        made.skipNodes_ = options.skipNodes;
        made.importTypes_ = options.importTypes;
        made.limits_ = options.limits;
        return Out::Success(Move(stage.Value()));
    }

    static Result<void> Validate(WorldBodyStage& stage) noexcept {
        if (stage.validated_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto corrupt = [&]() noexcept {
            SetDiagnostic(stage.diagnostic_, AssetDiagnosticCode::CorruptPackage);
            return Result<void>::Failure(ErrorCode::CorruptData);
        };
        // 삭제 표지는 호출자 인자라 graph Validate(InvalidArgument를 본문 손상으로 바꾼다) 전에
        // NodeTable로 길이와 선언 subobject 직접 표지를 본다. NodeTable을 못 읽으면 graph
        // Validate가 그 손상을 알린다.
        if (stage.skipNodes_.Size() != 0) {
            Array<GraphNodeTableEntry> entries(stage.allocator_);
            if (ReadGraphNodeTable(stage.allocator_, stage.bytes_, stage.limits_, entries)) {
                if (entries.Size() != stage.skipNodes_.Size()) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                for (usize node = 0; node < entries.Size(); ++node) {
                    if (stage.skipNodes_[node] != 0 &&
                        entries[node].kind == GraphNodeKindDeclaredSubobject) {
                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }
                }
            }
        }

        ObjectGraphInput input;
        input.bytes = stage.bytes_;
        input.importTypes = stage.importTypes_;
        if (auto valid = stage.graph_.Validate(input); !valid) {
            // 형이 바뀐 저장 필드(Reject — 쿠킹·사본·게임 본문)는 원인을 남긴다(32.131절 c2-D9).
            // 안내는 지금 할 수 있는 동작(옛 형으로 되돌림)까지다(c2-D11 b — 읽기 전용 풀기는
            // 후속).
            if (valid.Error() == ErrorCode::TypeMismatch && stage.retypedNote_.found) {
                Log::Error(LogWorldBody,
                           "{Label} stored field {Field} of type {Type} changed type (stored wire "
                           "{Wire}); restore the old field type to load it",
                           stage.label_, stage.retypedNote_.field, stage.retypedNote_.objectType,
                           stage.retypedNote_.storedWire);
            }

            const ErrorCode error = BodyError(valid.Error());
            if (error == ErrorCode::CorruptData) {
                return corrupt();
            }

            if (error == ErrorCode::NotFound) {
                LogLiveUnregisteredTypes(stage);
            }

            return Result<void>::Failure(error);
        }

        // 노드 타입 집합·버전: 모든 노드 타입이 표에 있고 버전이 같으며, 표의 모든 행이 노드에
        // 쓰인다. 선언 subobject 노드의 (소유 타입, Guid)도 표와 같은 집합이다.
        const usize count = stage.graph_.NodeCount();
        Array<bool> typeUsed(stage.allocator_);
        Array<bool> subobjectUsed(stage.allocator_);
        if (!typeUsed.TryResize(stage.types_.Size()) ||
            !subobjectUsed.TryResize(stage.subobjects_.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        usize removed = 0;
        bool untypedOwner = false;
        for (usize node = 0; node < count; ++node) {
            auto summary = stage.graph_.NodeSummary(node);
            if (!summary) {
                return Result<void>::Failure(summary.Error());
            }

            const GraphNodeSummary& value = summary.Value();
            // 타입이 빈 채 남는 것은 삭제된 선언 subobject 노드뿐이다(소유 노드 schema로 풀지
            // 않는다).
            removed += value.removed && value.declaredSubobject ? 1 : 0;
            if (value.vanished) {
                if (auto noted = stage.vanishedNodes_.TryPushBack(static_cast<uint32>(node));
                    !noted) {
                    return noted;
                }
            }

            // 표는 저장할 때 만들었으므로 저장한 타입(recordType)으로 찾는다. 그 뒤 소유 클래스의
            // SubobjectClass 교체가 바뀐 선언 subobject는 지금 타입의 행이 없다.
            // 표는 TypeId 정렬이라 이진 탐색한다(노드는 1M까지).
            usize low = 0;
            usize high = stage.types_.Size();
            while (low < high) {
                const usize middle = low + (high - low) / 2;
                if (BodyGuidLess(stage.types_[middle].type, value.recordType)) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }

            const usize row = low;
            // 건너뛴 노드(LP9)는 Record를 읽지 않아 버전이 없다 — 행 쓰임만 센다(Outer를 따라
            // 건너뛴 선언 subobject 노드는 타입도 없다).
            if (value.skipped) {
                if (row < stage.types_.Size() && stage.types_[row].type == value.recordType) {
                    typeUsed[row] = true;
                }
            } else if (row == stage.types_.Size() || stage.types_[row].type != value.recordType ||
                       stage.types_[row].schemaVersion != value.version) {
                return corrupt();
            } else {
                typeUsed[row] = true;
            }

            if (!value.declaredSubobject) {
                continue;
            }

            if (value.outer == 0 || value.outer > count) {
                return corrupt();
            }

            auto owner = stage.graph_.NodeSummary(value.outer - 1);
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            // 타입 없이 건너뛴 소유 노드(건너뛴 선언 subobject) 아래의 선언 subobject는 소유 타입을
            // 몰라 행과 맞출 수 없다.
            if (value.skipped && owner.Value().skipped && owner.Value().type == TypeId{}) {
                untypedOwner = true;
                continue;
            }

            usize match = stage.subobjects_.Size();
            for (usize index = 0; index < stage.subobjects_.Size(); ++index) {
                if (stage.subobjects_[index].owner == owner.Value().type &&
                    stage.subobjects_[index].subobject == value.subobjectId) {
                    match = index;
                    break;
                }
            }

            if (match == stage.subobjects_.Size()) {
                return corrupt();
            }

            subobjectUsed[match] = true;
        }

        // 건너뛴 노드가 있으면 그 타입만 쓰던 행(타입 없는 건너뛴 선언 subobject)이 쓰이지 않을 수
        // 있다 — 그때는 쓰이지 않는 행을 손상으로 보지 않는다(삭제 표지 skipNodes는 선언 subobject
        // 노드가 삭제됐을 때만 — 삭제된 객체 노드는 NodeTable 타입으로 행을 쓴다).
        for (const bool used : typeUsed) {
            if (!used && stage.skipHooks_.skipped == 0 && removed == 0) {
                return corrupt();
            }
        }

        for (const bool used : subobjectUsed) {
            if (!used && !untypedOwner) {
                return corrupt();
            }
        }

        if (auto narrowed = NarrowSkippedTypes(stage); !narrowed) {
            return narrowed;
        }

        if (auto noted = NoteVanished(stage); !noted) {
            return noted;
        }

        stage.validated_ = true;
        return Result<void>::Success();
    }

    // 표 판정이 미룬 미등록 타입 가운데 객체 노드가 쓰는 것을 실패 원인으로 남긴다.
    static void LogLiveUnregisteredTypes(WorldBodyStage& stage) noexcept {
        Array<GraphNodeTableEntry> entries(stage.allocator_);
        if (stage.unregisteredTypes_.IsEmpty() ||
            !ReadGraphNodeTable(stage.allocator_, stage.bytes_, stage.limits_, entries)) {
            return;
        }

        for (const TypeId& type : stage.unregisteredTypes_) {
            for (const GraphNodeTableEntry& entry : entries) {
                if (entry.kind == GraphNodeKindObject && entry.type == type) {
                    LogUnregisteredType(stage.label_, type);
                    break;
                }
            }
        }
    }

    // 사라진 선언 subobject(와 그 자손)만 쓰는 타입을 skippedTypes_에서 빼고, 표 판정이 미룬 알림을
    // 남긴다. 건너뛴 객체의 선언 subobject는 타입을 모르므로 그런 노드가 있으면 아무것도 빼지
    // 않는다.
    static Result<void> NarrowSkippedTypes(WorldBodyStage& stage) noexcept {
        if (!stage.deferredTypeNotice_ || stage.skippedTypes_.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<bool> live(stage.allocator_);
        if (!live.TryResize(stage.skippedTypes_.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        bool untyped = false;
        const usize count = stage.graph_.NodeCount();
        for (usize node = 0; node < count && !untyped; ++node) {
            auto summary = stage.graph_.NodeSummary(node);
            if (!summary) {
                return Result<void>::Failure(summary.Error());
            }

            const GraphNodeSummary& value = summary.Value();
            if (!value.skipped || value.removed) {
                continue;
            }

            untyped = value.type == TypeId{};
            for (usize index = 0; index < live.Size(); ++index) {
                live[index] = live[index] || stage.skippedTypes_[index] == value.type;
            }
        }

        usize kept = 0;
        for (usize index = 0; index < live.Size(); ++index) {
            if (untyped || live[index]) {
                stage.skippedTypes_[kept] = stage.skippedTypes_[index];
                LogSkippedType(stage.label_, stage.skippedTypes_[kept]);
                ++kept;
            }
        }

        return stage.skippedTypes_.TryResize(kept);
    }

    // 사라진 선언 subobject를 소유 클래스마다 하나의 알림으로 모은다(Finish가 남긴다).
    static Result<void> CollectVanished(const WorldBodyStage& stage,
                                        Array<WorldBodyVanishedNode>& out) noexcept {
        out.Clear();
        if (stage.vanishedNodes_.IsEmpty()) {
            return Result<void>::Success();
        }

        const Span<const ObjectHandle> nodes = stage.Nodes();
        Array<GraphNodeTableEntry> entries(out.GetAllocator());
        if (auto read =
                ReadGraphNodeTable(out.GetAllocator(), stage.bytes_, stage.limits_, entries);
            !read) {
            return read;
        }

        if (nodes.Size() != entries.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 자기를 건너뛰게 한 사라진 노드의 소유 노드 번호다(0 = 사라진 가지 밖). Outer가 늘 앞에
        // 있어 한 번에 정한다.
        Array<uint32> owners(out.GetAllocator());
        if (auto sized = owners.TryResize(entries.Size()); !sized) {
            return sized;
        }

        for (const uint32 node : stage.vanishedNodes_) {
            owners[node] = entries[node].outer;
        }

        for (usize index = 0; index < entries.Size(); ++index) {
            const GraphNodeTableEntry& entry = entries[index];
            if (entry.outer != 0 && owners[entry.outer - 1] != 0) {
                owners[index] = owners[entry.outer - 1];
            }

            if (owners[index] == 0) {
                continue;
            }

            WorldBodyVanishedNode found;
            found.owner = nodes[owners[index] - 1];
            auto header = ReadRecordHeader(entry.record);
            if (!header || found.owner.IsNull()) {
                continue;
            }

            found.type = header.Value().schema;
            if (auto pushed = out.TryPushBack(found); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    static Result<void> NoteVanished(WorldBodyStage& stage) noexcept {
        if (stage.vanishedNodes_.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<GraphNodeTableEntry> entries(stage.allocator_);
        if (auto read = ReadGraphNodeTable(stage.allocator_, stage.bytes_, stage.limits_, entries);
            !read) {
            return read;
        }

        for (const uint32 node : stage.vanishedNodes_) {
            const GraphNodeTableEntry& entry = entries[node];
            auto owner = stage.graph_.NodeSummary(entry.outer - 1);
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            WorldBodyStage::VanishedNotice* known = nullptr;
            for (WorldBodyStage::VanishedNotice& notice : stage.vanishedNotices_) {
                if (notice.owner == owner.Value().type) {
                    known = &notice;
                    break;
                }
            }

            if (known != nullptr) {
                ++known->count;
                continue;
            }

            WorldBodyStage::VanishedNotice notice;
            notice.owner = owner.Value().type;
            notice.count = 1;
            notice.subobject = entry.subobject;
            // 선언 subobject 노드에는 이름이 없으므로 이름 있는 가장 가까운 Outer를 적는다.
            for (uint32 outer = entry.outer; outer != 0; outer = entries[outer - 1].outer) {
                if (!entries[outer - 1].name.IsEmpty()) {
                    notice.object = entries[outer - 1].name;
                    break;
                }
            }

            if (auto header = ReadRecordHeader(entry.record)) {
                notice.component = header.Value().schema;
            }

            if (auto pushed = stage.vanishedNotices_.TryPushBack(notice); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    static void LogVanished(const WorldBodyStage& stage) noexcept {
        for (const WorldBodyStage::VanishedNotice& notice : stage.vanishedNotices_) {
            auto owner = stage.typeRegistry_.Acquire(notice.owner);
            auto component = stage.typeRegistry_.Acquire(notice.component);
            const StringView ownerName = owner ? RegisteredTypeName(owner.Value()) : StringView();
            const StringView componentName =
                component ? RegisteredTypeName(component.Value()) : StringView("unregistered type");
            Log::Warning(LogWorldBody,
                         "{Label} has {Count} subobjects that class {Class} ({Type}) no longer "
                         "declares; it opened without them and saving drops their values (first: "
                         "object {Object}, {ComponentClass} {Component}, subobject {Subobject})",
                         stage.label_, notice.count, ownerName, notice.owner, notice.object,
                         componentName, notice.component, notice.subobject);
        }
    }

    // 사라진 부분을 가리키던 필수 필드를 알린다(V9 — 채우기 전에는 저장과 쿠킹이 거부한다).
    static void LogEmptiedFields(const WorldBodyStage& stage) noexcept {
        if (stage.emptiedFields_.IsEmpty()) {
            return;
        }

        // 이름을 읽지 못해도 번호로 알린다.
        Array<GraphNodeTableEntry> entries(stage.allocator_);
        (void)ReadGraphNodeTable(stage.allocator_, stage.bytes_, stage.limits_, entries);
        for (const WorldBodyStage::EmptiedField& emptied : stage.emptiedFields_) {
            StringView object;
            for (uint32 node = emptied.node + 1; node != 0 && node <= entries.Size();
                 node = entries[node - 1].outer) {
                if (!entries[node - 1].name.IsEmpty()) {
                    object = entries[node - 1].name;
                    break;
                }
            }

            auto type = stage.typeRegistry_.Acquire(emptied.type);
            StringView field;
            if (type) {
                for (const FieldSchema& schema : type.Value().Schema().fields) {
                    if (schema.id == emptied.field) {
                        field = StringView(schema.name.Data(), schema.name.Size());
                        break;
                    }
                }
            }

            Log::Warning(LogWorldBody,
                         "{Label} leaves required field {Field} of object {Object} (node {Node}, "
                         "{Class}) empty because it referred to a subobject that is no longer "
                         "declared; set it before saving",
                         stage.label_, field, object, emptied.node,
                         type ? RegisteredTypeName(type.Value()) : StringView());
        }
    }

    // root 번호 목록을 객체를 만들기 전에 본다(범위·중복·Outer·건너뛴 노드).
    static Result<void> CheckRoots(WorldBodyStage& stage, Span<const uint32> rootNodes) noexcept {
        const usize count = stage.graph_.NodeCount();
        if (rootNodes.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize index = 0; index < rootNodes.Size(); ++index) {
            const uint32 node = rootNodes[index];
            if (node >= count) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            for (usize earlier = 0; earlier < index; ++earlier) {
                if (rootNodes[earlier] == node) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }

            auto summary = stage.graph_.NodeSummary(node);
            if (!summary) {
                return Result<void>::Failure(summary.Error());
            }

            if (summary.Value().outer != 0 || summary.Value().skipped) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return Result<void>::Success();
    }

    static Result<void> Commit(WorldBodyStage& stage, ConstructionContext& transaction,
                               Span<const uint32> rootNodes, Span<RootRef<Object>> out,
                               const WorldBodyPrepare& prepare) noexcept {
        // 입력 오류는 객체를 만들기 전에 transaction을 그 오류로 고정한다(호출자가 Rollback한다).
        if (!stage.validated_ || out.Size() != rootNodes.Size()) {
            (void)transaction.Fail(ErrorCode::InvalidArgument);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto checked = CheckRoots(stage, rootNodes); !checked) {
            (void)transaction.Fail(checked.Error());
            return checked;
        }

        // root 목록 자리도 객체를 만들기 전에 잡는다(할당 실패가 생성 뒤에 나지 않게).
        Array<ObjectHandle> roots(stage.allocator_);
        if (auto reserved = roots.TryReserve(rootNodes.Size()); !reserved) {
            (void)transaction.Fail(reserved.Error());
            return reserved;
        }

        auto staged = Stage(stage, transaction);
        if (!staged) {
            return Result<void>::Failure(staged.Error());
        }

        const Span<const ObjectHandle> nodes = staged.Value();
        if (prepare.prepare != nullptr) {
            if (auto prepared = prepare.prepare(transaction, nodes, prepare.user); !prepared) {
                (void)transaction.Fail(prepared.Error());
                return prepared;
            }
        }

        for (const uint32 node : rootNodes) {
            (void)roots.TryPushBack(nodes[node]);
        }

        if (auto committed = transaction.Commit(roots.View(), out); !committed) {
            return committed;
        }

        return Finish(stage);
    }

    static Result<Span<const ObjectHandle>> Stage(WorldBodyStage& stage,
                                                  ConstructionContext& transaction) noexcept {
        using Out = Result<Span<const ObjectHandle>>;
        auto created = Create(stage, transaction);
        if (!created) {
            return created;
        }

        if (auto applied = Apply(stage, transaction, {}); !applied) {
            return Out::Failure(applied.Error());
        }

        if (auto checked = Required(stage, transaction); !checked) {
            return Out::Failure(checked.Error());
        }

        return Out::Success(stage.graph_.Nodes());
    }

    // 실패한 Stage는 다시 쓰지 않는다(객체를 만든 뒤의 graph 실패는 되돌릴 수 없다 — 새 Stage).
    // 실패는 transaction을 고정한다(graph의 사전 확인 실패는 고정하지 않으므로 여기서 고정한다 —
    // 여러 본문 중 하나가 빠진 채 공개되지 않게, Fail은 먼저 고정된 오류를 덮지 않는다). 단계
    // 표지는 부르자마자 켠다(실패한 단계도 다시 부를 수 없다). failed_는 어느 단계든 실패하면 켜고,
    // 그 뒤의 모든 단계와 Finish를 InvalidArgument로 거부한다(afterApply 실패 뒤 Required가
    // 성공해 Finish 조건이 서지 않게).
    static Result<void> FailStage(WorldBodyStage& stage, ConstructionContext& transaction,
                                  ErrorCode error) noexcept {
        stage.failed_ = true;
        (void)transaction.Fail(error);
        return Result<void>::Failure(error);
    }

    static Result<Span<const ObjectHandle>> Create(WorldBodyStage& stage,
                                                   ConstructionContext& transaction) noexcept {
        using Out = Result<Span<const ObjectHandle>>;
        if (stage.failed_ || !stage.validated_ || stage.created_) {
            return Out::Failure(FailStage(stage, transaction, ErrorCode::InvalidArgument).Error());
        }

        stage.created_ = true;
        if (auto created = stage.graph_.CreateObjects(transaction); !created) {
            return Out::Failure(FailStage(stage, transaction, created.Error()).Error());
        }

        return Out::Success(stage.graph_.Nodes());
    }

    static Result<void> Apply(WorldBodyStage& stage, ConstructionContext& transaction,
                              Span<const ObjectHandle> imports) noexcept {
        if (stage.failed_ || !stage.created_ || stage.applied_) {
            return FailStage(stage, transaction, ErrorCode::InvalidArgument);
        }

        stage.applied_ = true;
        if (auto applied = stage.graph_.ApplyFields(transaction, imports); !applied) {
            return FailStage(stage, transaction, applied.Error());
        }

        // 필드 적용 뒤·Required 검사 전 콜백(프리팹 override — Docs/Design/Prefab 13.5절).
        if (stage.afterApply_ != nullptr) {
            if (auto after =
                    stage.afterApply_(transaction, stage.graph_.Nodes(), stage.afterApplyUser_);
                !after) {
                return FailStage(stage, transaction, after.Error());
            }
        }

        return Result<void>::Success();
    }

    static Result<void> Required(WorldBodyStage& stage, ConstructionContext& transaction) noexcept {
        if (stage.failed_ || !stage.applied_ || stage.staged_) {
            return FailStage(stage, transaction, ErrorCode::InvalidArgument);
        }

        stage.staged_ = true;
        if (auto checked = stage.graph_.CheckRequired(transaction); !checked) {
            return FailStage(stage, transaction, checked.Error());
        }

        return Result<void>::Success();
    }

    static Result<uint32> CountImports(const WorldBodyStage& stage, usize node,
                                       Span<const uint8> importMask) noexcept {
        return stage.graph_.CountImportReferences(node, importMask);
    }

    static Result<void> Finish(WorldBodyStage& stage) noexcept {
        if (stage.failed_ || !stage.staged_ || stage.finished_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 이벤트 바인딩 수는 쓰지 않는다(미해결 바인딩은 graph 진단으로 hooks에 간다). 표지는 성공
        // 뒤에 켠다(Commit 전 잘못된 호출의 거부가 Commit 뒤 정상 호출을 막지 않게).
        if (auto bound = stage.graph_.BindEvents(); !bound) {
            return Result<void>::Failure(bound.Error());
        }

        stage.finished_ = true;

        if (stage.skipHooks_.skipped != 0) {
            Log::Warning(LogWorldBody,
                         "{Label} skipped {Count} objects of unregistered types or objects that "
                         "require them; it opened without them",
                         stage.label_, stage.skipHooks_.skipped);
        }

        if (stage.skipHooks_.cleared != 0) {
            Log::Warning(LogWorldBody,
                         "{Label} left {Count} stored values empty because they use types that are "
                         "not registered (first: field {Field} of type {Type})",
                         stage.label_, stage.skipHooks_.cleared, stage.skipHooks_.clearedField,
                         stage.skipHooks_.clearedOwner);
        }

        LogVanished(stage);
        LogEmptiedFields(stage);
        return Result<void>::Success();
    }
};

Result<UniquePtr<WorldBodyStage>>
BeginWorldBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
               const ObjectAccessContext& access, Span<const uint8> bytes,
               const WorldBodyTables& tables, const WorldBodyLoadOptions& options) noexcept {
    return WorldBodyAccess::Begin(allocator, registry, types, access, bytes, tables, options);
}

Result<void> ValidateWorldBody(WorldBodyStage& stage) noexcept {
    return WorldBodyAccess::Validate(stage);
}

Result<void> CommitWorldBody(WorldBodyStage& stage, ConstructionContext& transaction,
                             Span<const uint32> rootNodes, Span<RootRef<Object>> out,
                             const WorldBodyPrepare& prepare) noexcept {
    return WorldBodyAccess::Commit(stage, transaction, rootNodes, out, prepare);
}

Result<void> CollectVanishedWorldBodyNodes(const WorldBodyStage& stage,
                                           Array<WorldBodyVanishedNode>& out) noexcept {
    return WorldBodyAccess::CollectVanished(stage, out);
}

Result<Span<const ObjectHandle>> StageWorldBodyObjects(WorldBodyStage& stage,
                                                       ConstructionContext& transaction) noexcept {
    return WorldBodyAccess::Stage(stage, transaction);
}

Result<Span<const ObjectHandle>> CreateWorldBodyObjects(WorldBodyStage& stage,
                                                        ConstructionContext& transaction) noexcept {
    return WorldBodyAccess::Create(stage, transaction);
}

Result<void> ApplyWorldBodyFields(WorldBodyStage& stage, ConstructionContext& transaction,
                                  Span<const ObjectHandle> imports) noexcept {
    return WorldBodyAccess::Apply(stage, transaction, imports);
}

Result<void> CheckWorldBodyRequired(WorldBodyStage& stage,
                                    ConstructionContext& transaction) noexcept {
    return WorldBodyAccess::Required(stage, transaction);
}

Result<uint32> CountWorldBodyImportReferences(const WorldBodyStage& stage, usize node,
                                              Span<const uint8> importMask) noexcept {
    return WorldBodyAccess::CountImports(stage, node, importMask);
}

Result<void> FinishWorldBodyCommit(WorldBodyStage& stage) noexcept {
    return WorldBodyAccess::Finish(stage);
}

} // namespace rocks
