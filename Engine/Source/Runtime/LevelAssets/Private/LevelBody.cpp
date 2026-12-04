#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <LevelAssets/LevelBody.h>
#include <Compression/Compression.h>
#include <Core/Algorithms.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SoftEntityId.generated.h>

// 레벨 본문 표 만들기·해석이다(Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.5절,
// 03-SaveLoad.ko.md 3.1절).
namespace rocks {

namespace {

constexpr LogCategory LogLevelBody{"LevelAssets"};

// Guid 정렬 키(high, low)다.
bool BodyGuidLess(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

bool SubobjectLess(const LevelBodySubobject& left, const LevelBodySubobject& right) noexcept {
    return left.owner != right.owner ? BodyGuidLess(left.owner, right.owner)
                                     : BodyGuidLess(left.subobject, right.subobject);
}

// lease 클래스의 configuration 구성 기본값 지문이다(레코드 없는 타입은 0 — 2.5절).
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

// 본문 인코딩의 graph hook이다: Soft 값 쓰임을 모으고 SoftEntityId 값의 entity를 모은다(저장은
// 값을 바꾸지 않는다).
class EncodeHooks final : public FieldCodecHooks {
public:
    EncodeHooks(Allocator& allocator, LevelBodySoftRewrite rewrite) noexcept
        : allocator_(allocator), rewrite_(rewrite), uses_(allocator), entities_(allocator) {
    }

    Result<AssetId> SubstituteSoftReference(const SoftReferenceInfo& info) noexcept override {
        const bool self = !rewrite_.from.IsNull() && info.asset == rewrite_.from;
        return Result<AssetId>::Success(self ? rewrite_.to : info.asset);
    }

    Result<void> CollectSoftReference(const SoftReferenceInfo& info) noexcept override {
        LevelBodySoftUse use(allocator_);
        if (auto assigned = use.value.TryAssign(info.asset, info.objectPath); !assigned) {
            return assigned;
        }

        const bool editorOnly = HasFlag(info.effectiveFlags, FieldFlags::EditorOnly);
        const bool lazy = HasFlag(info.effectiveFlags, FieldFlags::LazyLoad);
        use.editorOnly = editorOnly;
        use.lazy = !editorOnly && lazy;
        use.plain = !editorOnly && !lazy;
        use.required = HasFlag(info.effectiveFlags, FieldFlags::Required);
        return uses_.TryPushBack(Move(use));
    }

    Result<const void*> SubstituteStruct(const FieldCodecFrame&, TypeId type, const void*,
                                         const void* in) noexcept override {
        if (type == GeneratedType<SoftEntityId>::Id()) {
            const Guid entity = static_cast<const SoftEntityId*>(in)->entity;
            if (!(entity == Guid{})) {
                if (auto pushed = entities_.TryPushBack(entity); !pushed) {
                    return Result<const void*>::Failure(pushed.Error());
                }
            }
        }

        return Result<const void*>::Success(in);
    }

    Array<LevelBodySoftUse>& Uses() noexcept {
        return uses_;
    }

    Array<Guid>& Entities() noexcept {
        return entities_;
    }

private:
    Allocator& allocator_;
    LevelBodySoftRewrite rewrite_;
    Array<LevelBodySoftUse> uses_;
    Array<Guid> entities_;
};

bool SoftUseLess(const LevelBodySoftUse& left, const LevelBodySoftUse& right) noexcept {
    if (!(left.value.asset == right.value.asset)) {
        return BodyGuidLess(left.value.asset.value, right.value.asset.value);
    }

    return StringView::CompareBytes(left.value.objectPath.View(), right.value.objectPath.View()) <
           0;
}

} // namespace

Result<void> EncodeLevelBody(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                             const ObjectAccessContext& access, ObjectHandle level,
                             LevelSaveConfig config, LevelBodyEncodeResult& out,
                             LevelBodySoftRewrite rewrite) noexcept {
    out.bytes.Clear();
    out.softUses.Clear();
    out.crossLevelEntities.Clear();
    out.actorCount = 0;
    const bool cooked = config == LevelSaveConfig::Cooked;

    // 이 본문 Actor의 entityGuid(같은 Level 값 — WE-D19)와 Actor 수.
    Array<Guid> own(allocator);
    {
        auto borrowed = objects.Resolve<Level>(access, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const Span<const ObjectHandle> actors = value.Value()->Actors();
        if (auto reserved = own.TryReserve(actors.Size()); !reserved) {
            return reserved;
        }

        for (const ObjectHandle actor : actors) {
            if (actor.IsNull()) {
                continue;
            }

            auto owner = objects.Resolve<Actor>(access, actor);
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            auto pointer = owner.Value().Get();
            if (!pointer) {
                return Result<void>::Failure(pointer.Error());
            }

            (void)own.TryPushBack(pointer.Value()->GetEntityGuid());
            ++out.actorCount;
        }
    }

    EncodeHooks hooks(allocator, rewrite);
    ObjectGraphSaveOptions options;
    options.limits = MakeLevelGraphLimits();
    options.hooks = &hooks;
    options.externals = GraphExternalPolicy::Include;
    options.writeNodeTable = true;
    options.baseline = cooked ? GraphBaseline::Cooked : GraphBaseline::Editor;
    options.policy.rejectMissingRequired = true;
    if (cooked) {
        options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
        options.unsaveableTypeFlags |= static_cast<uint32>(TypeFlags::EditorOnly);
    }

    auto saved = SaveObjectGraph(allocator, objects, access, level, options);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    out.bytes = Move(saved.Value());
    if (auto described = DescribeLevelBody(allocator, objects, types, access, out.bytes.View(),
                                           cooked ? ClassDefaultsConfiguration::Cooked
                                                  : ClassDefaultsConfiguration::Editor,
                                           out.description);
        !described) {
        return described;
    }

    // Soft 쓰임을 (asset, 경로)로 합친다.
    Array<LevelBodySoftUse>& uses = hooks.Uses();
    algo::Sort(uses.View(), &SoftUseLess);
    for (LevelBodySoftUse& use : uses) {
        if (!out.softUses.IsEmpty() && out.softUses[out.softUses.Size() - 1].value == use.value) {
            LevelBodySoftUse& merged = out.softUses[out.softUses.Size() - 1];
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

    // 다른 Level 값의 entity(이 본문 Actor의 원래 값이 아닌 것).
    algo::Sort(own.View(), &BodyGuidLess);
    Array<Guid>& entities = hooks.Entities();
    algo::Sort(entities.View(), &BodyGuidLess);
    for (const Guid& entity : entities) {
        usize low = 0;
        usize high = own.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (BodyGuidLess(own[middle], entity)) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        const bool sameLevel = low < own.Size() && own[low] == entity;
        const bool repeated = !out.crossLevelEntities.IsEmpty() &&
                              out.crossLevelEntities[out.crossLevelEntities.Size() - 1] == entity;
        if (sameLevel || repeated) {
            continue;
        }

        if (auto pushed = out.crossLevelEntities.TryPushBack(entity); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

ObjectGraphLimits MakeLevelGraphLimits() noexcept {
    ObjectGraphLimits limits;
    limits.maxObjects = MaxLevelObjects;
    limits.maxExternalReferences = 0;
    limits.maxTotalFields = MaxLevelTotalFields;
    limits.maxTotalElements = MaxLevelTotalElements;
    limits.maxBytes = MaxLevelBodyBytes;
    limits.maxValueBytes = MaxLevelValueBytes;
    limits.maxWork = 8 * (uint64{MaxLevelTotalFields} + uint64{MaxLevelTotalElements} +
                          uint64{MaxLevelBodyBytes});
    limits.maxMigrationBytes = MaxLevelValueBytes;
    return limits;
}

Result<Span<const uint8>> DecodeLevelBodyBytes(LevelBodyCodec codec, uint64 rawBytes,
                                               Span<const uint8> stored,
                                               Array<uint8>& scratch) noexcept {
    using Out = Result<Span<const uint8>>;
    if (codec == LevelBodyCodec::None) {
        return rawBytes == 0 ? Out::Success(stored) : Out::Failure(ErrorCode::CorruptData);
    }

    if (codec != LevelBodyCodec::Zstd || rawBytes == 0 || rawBytes > MaxLevelBodyBytes) {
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

Result<void> CompressLevelBodyBytes(Span<const uint8> raw, Array<uint8>& out) noexcept {
    out.Clear();
    if (raw.IsEmpty() || raw.Size() > MaxLevelBodyBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto settings = CompressionSettings::TryDefault(CompressionFormat::Zstd);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    auto packed = TryCompressAppend(settings.Value(), raw, out);
    return packed ? Result<void>::Success() : Result<void>::Failure(packed.Error());
}

Result<void> LevelTypeFingerprints(Allocator& allocator, TypeRegistry& types, TypeId type,
                                   ClassDefaultsConfiguration configuration,
                                   LevelTypeFingerprint& out) noexcept {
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
    if (lease.Value().Schema().subobjects.IsEmpty()) {
        return Result<void>::Success();
    }

    ClassDefaultsDiagnostic diagnostic;
    auto entries = AcquireSubobjectDefaults(lease.Value(), allocator, &diagnostic);
    if (!entries) {
        return entries.Error() == ErrorCode::Unsupported ? Result<void>::Success()
                                                         : Result<void>::Failure(entries.Error());
    }

    if (auto reserved = out.subobjects.TryReserve(entries.Value().Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < entries.Value().Size(); ++index) {
        if (auto pushed =
                out.subobjects.TryPushBack(entries.Value()[index].Fingerprint(configuration));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> DescribeLevelBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                               const ObjectAccessContext& access, Span<const uint8> bytes,
                               ClassDefaultsConfiguration configuration,
                               LevelBodyDescription& out) noexcept {
    out.types.Clear();
    out.subobjects.Clear();
    out.objectCount = 0;
    ObjectGraphLoadOptions options;
    options.limits = MakeLevelGraphLimits();
    if (configuration == ClassDefaultsConfiguration::Cooked) {
        options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
    }

    ObjectGraphStage stage(allocator, registry, types, access, options);
    ObjectGraphInput input;
    input.bytes = bytes;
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

        LevelBodyType row;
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

        LevelBodySubobject row;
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

// 건너뛰기면 graph 옵션의 hooks를 건너뛰기 hook으로 바꾼다(호출자 hook은 그 hook이 넘긴다).
ObjectGraphLoadOptions WithSkipHooks(const ObjectGraphLoadOptions& options, FieldCodecHooks& skip,
                                     bool skipUnknownTypes) noexcept {
    ObjectGraphLoadOptions graph = options;
    if (skipUnknownTypes) {
        graph.hooks = &skip;
        graph.skipUnknownNodeTypes = true;
    }

    return graph;
}

} // namespace

LevelBodyStage::LevelBodyStage(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                               const ObjectAccessContext& access, Span<const uint8> bytes,
                               const ObjectGraphLoadOptions& options,
                               bool skipUnknownTypes) noexcept
    : allocator_(allocator), bytes_(bytes),
      graph_(allocator, registry, types, access,
             WithSkipHooks(options, skipHooks_, skipUnknownTypes)),
      types_(allocator), subobjects_(allocator), changedDefaults_(allocator) {
    skipHooks_.user = options.hooks;
}

// LevelBodyStage 내부 칸에 닿는 단계 함수들의 문이다.
struct LevelBodyAccess {
    static Result<UniquePtr<LevelBodyStage>>
    Begin(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
          const ObjectAccessContext& access, Span<const uint8> bytes, const LevelBodyTables& tables,
          const LevelBodyLoadOptions& options) noexcept {
        using Out = Result<UniquePtr<LevelBodyStage>>;
        SetDiagnostic(options.diagnostic, AssetDiagnosticCode::None);
        auto corrupt = [&]() noexcept {
            SetDiagnostic(options.diagnostic, AssetDiagnosticCode::CorruptPackage);
            return Out::Failure(ErrorCode::CorruptData);
        };
        auto unsupported = [&](AssetDiagnosticCode code) noexcept {
            SetDiagnostic(options.diagnostic, code);
            return Out::Failure(ErrorCode::Unsupported);
        };
        const bool editor = options.configuration == ClassDefaultsConfiguration::Editor;

        // 표 정렬·중복(2.5절).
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

        bool readOnly = false;
        Array<TypeId> changed(allocator);
        auto noteChanged = [&](const TypeId& type) noexcept -> Result<void> {
            for (const TypeId& seen : changed) {
                if (seen == type) {
                    return Result<void>::Success();
                }
            }

            usize at = 0;
            while (at < changed.Size() && BodyGuidLess(changed[at], type)) {
                ++at;
            }

            return changed.TryInsert(type, at);
        };

        for (const LevelBodyType& row : tables.types) {
            auto lease = types.Acquire(row.type);
            if (!lease && lease.Error() == ErrorCode::NotFound && options.skipUnknownTypes) {
                // 건너뛸 타입이다(지문 판정 밖 — 노드 수는 Validate가 센다, 2.5절 LP9).
                Log::Warning(LogLevelBody,
                             "Level body node type {Type} is not registered; its objects are "
                             "skipped and the level opens without them",
                             row.type);
                continue;
            }

            if (!lease) {
                if (lease.Error() == ErrorCode::NotFound) {
                    Log::Error(LogLevelBody,
                               "Level body node type {Type} is not registered; the level cannot "
                               "be opened until its module is loaded or the actors are removed",
                               row.type);
                }

                return Out::Failure(lease.Error());
            }

            const uint32 current = lease.Value().Schema().version;
            if (row.schemaVersion < current) {
                Log::Error(LogLevelBody,
                           "Level body type {Type} was saved at schema version {Saved} but the "
                           "current version is {Current}; class migration is not available",
                           row.type, row.schemaVersion, current);
                return unsupported(AssetDiagnosticCode::UnsupportedVersion);
            }

            if (row.schemaVersion > current) {
                if (!editor) {
                    return unsupported(AssetDiagnosticCode::UnsupportedVersion);
                }

                if (options.hooks == nullptr) {
                    return unsupported(AssetDiagnosticCode::NewerVersion);
                }

                readOnly = true;
            }

            auto fingerprint = TypeFingerprint(lease.Value(), options.configuration, allocator);
            if (!fingerprint) {
                return Out::Failure(fingerprint.Error());
            }

            if (fingerprint.Value() != row.classDefaults) {
                if (!editor) {
                    return unsupported(AssetDiagnosticCode::UnsupportedVersion);
                }

                if (auto noted = noteChanged(row.type); !noted) {
                    return Out::Failure(noted.Error());
                }
            }
        }

        for (const LevelBodySubobject& row : tables.subobjects) {
            auto owner = types.Acquire(row.owner);
            if (!owner && owner.Error() == ErrorCode::NotFound && options.skipUnknownTypes) {
                continue;
            }

            if (!owner) {
                return Out::Failure(owner.Error());
            }

            auto fingerprint = SubobjectFingerprint(owner.Value(), row.subobject,
                                                    options.configuration, allocator);
            if (!fingerprint) {
                if (fingerprint.Error() == ErrorCode::CorruptData) {
                    return corrupt();
                }

                return Out::Failure(fingerprint.Error());
            }

            if (fingerprint.Value() != row.defaults) {
                if (!editor) {
                    return unsupported(AssetDiagnosticCode::UnsupportedVersion);
                }

                if (auto noted = noteChanged(row.owner); !noted) {
                    return Out::Failure(noted.Error());
                }
            }
        }

        for (const TypeId& type : changed) {
            Log::Warning(LogLevelBody,
                         "Level body type {Type} has different class defaults than when it was "
                         "saved; values left at the defaults now read the new defaults",
                         type);
        }

        ObjectGraphLoadOptions graph;
        graph.limits = MakeLevelGraphLimits();
        graph.keepUnresolvedEventBindings = options.keepUnresolvedEventBindings;
        graph.hooks = options.hooks;
        if (!editor) {
            graph.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
        }

        if (readOnly) {
            graph.policy.newerVersion = NewerVersionPolicy::LoadNewerSkippingUnknown;
        }

        auto stage = UniquePtr<LevelBodyStage>::TryMake(
            allocator, allocator, registry, types, access, bytes, graph, options.skipUnknownTypes);
        if (!stage) {
            return Out::Failure(stage.Error());
        }

        LevelBodyStage& made = *stage.Value();
        if (auto copied = made.types_.TryAppend(tables.types); !copied) {
            return Out::Failure(copied.Error());
        }

        if (auto copied = made.subobjects_.TryAppend(tables.subobjects); !copied) {
            return Out::Failure(copied.Error());
        }

        made.changedDefaults_ = Move(changed);
        made.readOnly_ = readOnly;
        made.diagnostic_ = options.diagnostic;
        return Out::Success(Move(stage.Value()));
    }

    static Result<void> Validate(LevelBodyStage& stage) noexcept {
        if (stage.validated_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto corrupt = [&]() noexcept {
            SetDiagnostic(stage.diagnostic_, AssetDiagnosticCode::CorruptPackage);
            return Result<void>::Failure(ErrorCode::CorruptData);
        };
        ObjectGraphInput input;
        input.bytes = stage.bytes_;
        if (auto valid = stage.graph_.Validate(input); !valid) {
            const ErrorCode error = BodyError(valid.Error());
            if (error == ErrorCode::CorruptData) {
                return corrupt();
            }

            return Result<void>::Failure(error);
        }

        // 노드 타입 집합·버전(2.5절): 모든 노드 타입이 표에 있고 버전이 같으며, 표의 모든 행이
        // 노드에 쓰인다. 선언 subobject 노드의 (소유 타입, Guid)도 표와 같은 집합이다.
        const usize count = stage.graph_.NodeCount();
        Array<bool> typeUsed(stage.allocator_);
        Array<bool> subobjectUsed(stage.allocator_);
        if (!typeUsed.TryResize(stage.types_.Size()) ||
            !subobjectUsed.TryResize(stage.subobjects_.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize node = 0; node < count; ++node) {
            auto summary = stage.graph_.NodeSummary(node);
            if (!summary) {
                return Result<void>::Failure(summary.Error());
            }

            const GraphNodeSummary& value = summary.Value();
            // 표는 TypeId 정렬이라 이진 탐색한다(노드는 1M까지).
            usize low = 0;
            usize high = stage.types_.Size();
            while (low < high) {
                const usize middle = low + (high - low) / 2;
                if (BodyGuidLess(stage.types_[middle].type, value.type)) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }

            const usize row = low;
            // 건너뛴 노드(LP9)는 Record를 읽지 않아 버전이 없다 — 행 쓰임만 센다(Outer를 따라
            // 건너뛴 선언 subobject 노드는 타입도 없다).
            if (value.skipped) {
                if (row < stage.types_.Size() && stage.types_[row].type == value.type) {
                    typeUsed[row] = true;
                }
            } else if (row == stage.types_.Size() || stage.types_[row].type != value.type ||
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
        // 있다 — 그때는 쓰이지 않는 행을 손상으로 보지 않는다.
        for (const bool used : typeUsed) {
            if (!used && stage.skipHooks_.skipped == 0) {
                return corrupt();
            }
        }

        for (const bool used : subobjectUsed) {
            if (!used) {
                return corrupt();
            }
        }

        stage.validated_ = true;
        return Result<void>::Success();
    }

    static Result<RootRef<Object>> Commit(LevelBodyStage& stage, ConstructionContext& transaction,
                                          const LevelBodyPrepare& prepare) noexcept {
        using Out = Result<RootRef<Object>>;
        if (!stage.validated_) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        if (auto created = stage.graph_.CreateObjects(transaction); !created) {
            return Out::Failure(created.Error());
        }

        if (auto applied = stage.graph_.ApplyFields(transaction); !applied) {
            return Out::Failure(applied.Error());
        }

        if (auto checked = stage.graph_.CheckRequired(transaction); !checked) {
            return Out::Failure(checked.Error());
        }

        const Span<const ObjectHandle> nodes = stage.graph_.Nodes();
        if (prepare.prepare != nullptr) {
            if (auto prepared = prepare.prepare(transaction, nodes, prepare.user); !prepared) {
                return Out::Failure(prepared.Error());
            }
        }

        const ObjectHandle roots[] = {nodes[0]};
        RootRef<Object> held[1];
        if (auto committed = transaction.Commit(roots, held); !committed) {
            return Out::Failure(committed.Error());
        }

        // 이벤트 바인딩 수는 쓰지 않는다(미해결 바인딩은 graph 진단으로 hooks에 간다).
        if (auto bound = stage.graph_.BindEvents(); !bound) {
            return Out::Failure(bound.Error());
        }

        if (stage.skipHooks_.skipped != 0) {
            Log::Warning(LogLevelBody,
                         "Level body skipped {Count} objects of unregistered types or objects "
                         "that require them; the level opened without them",
                         stage.skipHooks_.skipped);
        }

        return Out::Success(Move(held[0]));
    }
};

Result<UniquePtr<LevelBodyStage>>
BeginLevelBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
               const ObjectAccessContext& access, Span<const uint8> bytes,
               const LevelBodyTables& tables, const LevelBodyLoadOptions& options) noexcept {
    return LevelBodyAccess::Begin(allocator, registry, types, access, bytes, tables, options);
}

Result<void> ValidateLevelBody(LevelBodyStage& stage) noexcept {
    return LevelBodyAccess::Validate(stage);
}

Result<RootRef<Object>> CommitLevelBody(LevelBodyStage& stage, ConstructionContext& transaction,
                                        const LevelBodyPrepare& prepare) noexcept {
    return LevelBodyAccess::Commit(stage, transaction, prepare);
}

} // namespace rocks
