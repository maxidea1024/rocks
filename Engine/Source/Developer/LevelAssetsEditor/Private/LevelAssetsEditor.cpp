#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Containers/HashMap.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelDuplicateRecord.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <World/Actor.generated.h>
#include <World/EntityRemap.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldBody/WorldBodyRegistryBinding.h>

#include "LevelComponentRows.h"
#include "LevelEmbeddedLevels.h"
#include "LevelEntityOrder.h"

// 레벨 패키지 편집기 도구다(Docs/Design/LevelPackage 2.4·3.2절).
namespace rocks {

namespace {

// 새 레벨 본문을 만드는 임시 Registry의 문맥 값이다(다른 Registry와 겹치지 않는 표지).
constexpr ContextId NewLevelRegistryContext{0x4e45574c45564cull, 1};

// Guid 표준 문자열(36자)을 담는 칸이다.
constexpr usize GuidTextBytes = 40;

// value를 10진 문자열로 buffer에 쓰고 그 view를 돌려준다.
StringView Decimal(uint32 value, char (&buffer)[16]) noexcept {
    usize at = sizeof(buffer);
    do {
        buffer[--at] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);

    return StringView(buffer + at, sizeof(buffer) - at);
}

bool AssetOrderLess(const AssetId& left, const AssetId& right) noexcept {
    return level_entity_order::Less(left.value, right.value);
}

// id를 값으로 하는 태그 key를 더한다.
Result<void> AddAssetTag(AssetTagSink& sink, StringView key, const AssetId& id) noexcept {
    char storage[GuidTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat("{}", id); !formatted) {
        return formatted;
    }

    return sink.Add(key, text.View());
}

#if ROCKS_WITH_EDITOR_DATA
// rows의 레벨마다 key 태그 하나를 더한다(id 순 — 같은 레벨을 가리키는 행은 하나다).
Result<void> AddLevelTags(AssetTagSink& sink, StringView key,
                          const Array<LevelInstanceRow>& rows) noexcept {
    Array<AssetId> levels(rows.GetAllocator());
    for (const LevelInstanceRow& row : rows) {
        if (auto pushed = levels.TryPushBack(row.level); !pushed) {
            return pushed;
        }
    }

    algo::Sort(levels.View(), &AssetOrderLess);
    for (usize index = 0; index < levels.Size(); ++index) {
        if (index != 0 && levels[index] == levels[index - 1]) {
            continue;
        }

        if (auto added = AddAssetTag(sink, key, levels[index]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}
#endif

Result<void> LevelTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto asset = context.registry.Resolve<LevelAsset>(context.access, context.object);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto value = asset.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    char objects[16];
    char actors[16];
    if (auto added = sink.Add(LevelObjectsTagKey, Decimal(value.Value()->objectCount, objects));
        !added) {
        return added;
    }

    if (auto added = sink.Add(LevelActorsTagKey, Decimal(value.Value()->actorCount, actors));
        !added) {
        return added;
    }

    for (const WorldBodyType& row : value.Value()->bodyTypes) {
        char storage[GuidTextBytes];
        FixedStringBuilder text{Span<char>(storage)};
        if (auto formatted = text.TryAppendFormat("{}", row.type); !formatted) {
            return formatted;
        }

        if (auto added = sink.Add(LevelBodyTypeTagKey, text.View()); !added) {
            return added;
        }
    }

    // 조명 자료 대상이다(Docs/Design/Ignis 14.6.9절 IG1c2 — 레벨 쿠킹 처리기가 Follow로 판정).
    const AssetId lighting = value.Value()->lightingData.asset;
    if (!lighting.IsNull()) {
        if (auto added = AddAssetTag(sink, LevelLightingDataTagKey, lighting); !added) {
            return added;
        }
    }

    const AssetId hlod = value.Value()->hlodData.asset;
    if (!hlod.IsNull()) {
        if (auto added = AddAssetTag(sink, LevelHlodDataTagKey, hlod); !added) {
            return added;
        }
    }

    // 스트리밍 여부와 굽는 레벨이다(Docs/Design/WorldStreaming 3.8절 7).
    if (value.Value()->streaming) {
        if (auto added = sink.Add(LevelStreamingTagKey, "1"); !added) {
            return added;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    // 배치 원소가 더하는 노드 타입 가운데 본문 표에 없는 것이다(Docs/Design/Prefab/
    // 29-Pf8Cook.ko.md 16.37.3절 B5 — 레벨 쿠킹 키가 그 타입 기본값을 본다).
    for (const Guid& type : value.Value()->placementTypes) {
        bool inBody = false;
        for (const WorldBodyType& row : value.Value()->bodyTypes) {
            inBody = inBody || row.type == type;
        }

        if (inBody) {
            continue;
        }

        char storage[GuidTextBytes];
        FixedStringBuilder text{Span<char>(storage)};
        if (auto formatted = text.TryAppendFormat("{}", type); !formatted) {
            return formatted;
        }

        if (auto added = sink.Add(LevelBodyTypeTagKey, text.View()); !added) {
            return added;
        }
    }

    for (const LevelNodeTag& tag : value.Value()->nodeTags) {
        // 에셋 값은 sink가 묶음 복제의 사본 id로 바꾼다.
        const StringView key = tag.key.View();
        const AssetId asset = tag.asset.asset;
        Result<void> added = Result<void>::Success();
        if (asset.IsNull()) {
            added = sink.Add(key, tag.value.View());
        } else if (IsDerivedAssetTagKey(key)) {
            const usize prefix = DerivedAssetTagPrefix.ByteCount();
            added = sink.AddDerivedAsset(
                {key.SliceBytes(prefix, key.ByteCount() - prefix), asset, tag.value.View()});
        } else {
            added = sink.AddAsset(key, asset);
        }

        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    if (auto added = AddLevelTags(sink, LevelEmbeddedLevelTagKey, value.Value()->embeddedLevels);
        !added) {
        return added;
    }

    if (auto added =
            AddLevelTags(sink, LevelStandaloneLevelTagKey, value.Value()->standaloneLevels);
        !added) {
        return added;
    }
#endif

    return Result<void>::Success();
}

template <class T>
Result<T> Fail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error, AssetId asset,
               AssetId related = {}) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = code;
        failure->error = error;
        failure->asset = asset;
        failure->related = related;
    }

    return Result<T>::Failure(error);
}

// 새 레벨 본문 필드 쓰기의 입력이다.
struct NewLevelFields {
    BulkDataRef body;
    const WorldBodyDescription* description = nullptr;
    uint32 actorCount = 0;
    Span<const StreamingActorDescriptor> streamingDescriptors;
};

Result<void> WriteNewLevelFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle asset, void* user) noexcept {
    const NewLevelFields& fields = *static_cast<const NewLevelFields*>(user);
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    LevelAsset& level = *value.Value();
    level.body = fields.body;
    level.bodyTypes.Clear();
    level.bodySubobjects.Clear();
    if (auto copied = level.bodyTypes.TryAppend(fields.description->types.View()); !copied) {
        return copied;
    }

    if (auto copied = level.bodySubobjects.TryAppend(fields.description->subobjects.View());
        !copied) {
        return copied;
    }

    level.objectCount = fields.description->objectCount;
    level.actorCount = fields.actorCount;
    level.streamingDescriptors.Clear();
    return CopyStreamingDescriptors(fields.streamingDescriptors, level.streamingDescriptors);
}

constexpr LogCategory LogLevelDuplicate{"LevelAssets"};

// 다시 인코딩한 본문의 표가 원본 대표 에셋 필드와 같은지다(복제는 대표 에셋 필드를 원본 그대로
// 옮기므로 본문과 표가 맞아야 사본이 열린다 — 4.2절).
bool SameTables(const WorldBodyDescription& description, Span<const WorldBodyType> types,
                Span<const WorldBodySubobject> subobjects, uint32 objectCount) noexcept {
    if (description.objectCount != objectCount || description.types.Size() != types.Size() ||
        description.subobjects.Size() != subobjects.Size()) {
        return false;
    }

    for (usize index = 0; index < types.Size(); ++index) {
        const WorldBodyType& made = description.types[index];
        const WorldBodyType& kept = types[index];
        if (made.type != kept.type || made.schemaVersion != kept.schemaVersion ||
            made.classDefaults != kept.classDefaults) {
            return false;
        }
    }

    for (usize index = 0; index < subobjects.Size(); ++index) {
        const WorldBodySubobject& made = description.subobjects[index];
        const WorldBodySubobject& kept = subobjects[index];
        if (made.owner != kept.owner || made.subobject != kept.subobject ||
            made.defaults != kept.defaults) {
            return false;
        }
    }

    return true;
}

// 원본 레벨이 연 Hard 의존 대표 객체 하나다(배치 hook의 원형 조회 — Prefab 14.9절).
struct DuplicateAsset {
    AssetId id;
    ObjectHandle object;
};

bool DuplicateAssetLess(const DuplicateAsset& left, const DuplicateAsset& right) noexcept {
    return level_entity_order::Less(left.id.value, right.id.value);
}

// 레벨 복제 다시 매기기의 user다(issue·issueInstance·placement·assets.find가 같이 쓴다).
struct DuplicateRemap {
    explicit DuplicateRemap(Allocator& allocator) noexcept : assets(allocator) {
    }

    AssetId fresh;
    const AssetTypeHookTable* table = nullptr;
    // Soft 값 바꾸기 표다(from 정렬 — 묶음 복제는 묶음 표, 평범한 복제는 원본 → 사본 하나,
    // Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G3·G5).
    Span<const PackageAssetRemap> soft;
    // 더할 다른 레벨 값 대응이다(from 정렬 — 묶음의 다른 레벨 기록을 합친 표, Prefab 16.39.2절 G9
    // PA1f3c2).
    Span<const EntityRemap> crossLevel;
    // AssetId 순이다.
    Array<DuplicateAsset> assets;
};

// 다시 매기기에 다른 레벨 값 대응을 더한다(RemapEntities deriveExpanded — 리플렉션 SoftEntityId
// 값과 배치 원소 payload 값이 같은 표로 바뀐다).
Result<void> AddCrossLevelRemaps(void* user, Array<EntityRemap>& out) noexcept {
    if (!out.TryAppend(static_cast<const DuplicateRemap*>(user)->crossLevel)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 배치 원소 payload 안 Soft 값의 사본 id다(EntityRemapAssets::softAsset — G5).
AssetId RemapDuplicateSoftAsset(void* user, AssetId asset) noexcept {
    return RemapPackageAssetId(static_cast<const DuplicateRemap*>(user)->soft, asset);
}

// 복제의 Entity ID 새 값이다(4.2절 — DeriveGuid(DuplicatedEntityDomain, 사본 id, 옛 값), 결정적).
Guid DuplicatedEntityGuid(AssetId fresh, const Guid& old) noexcept {
    return DeriveGuid(World::DuplicatedEntityDomain, fresh.value, old);
}

Result<Guid> IssueDuplicatedEntity(void* user, Guid old) noexcept {
    return Result<Guid>::Success(
        DuplicatedEntityGuid(static_cast<const DuplicateRemap*>(user)->fresh, old));
}

// 복제의 배치 인스턴스 Guid 새 값이다(Prefab 14.9절 — Entity ID와 다른 도메인).
Guid DuplicatedPlacementGuid(AssetId fresh, const Guid& old) noexcept {
    return DeriveGuid(World::DuplicatedPlacementDomain, fresh.value, old);
}

Result<Guid> IssueDuplicatedPlacement(void* user, Guid old) noexcept {
    return Result<Guid>::Success(
        DuplicatedPlacementGuid(static_cast<const DuplicateRemap*>(user)->fresh, old));
}

// 배치 원소 타입의 다시 매기기 hook이다(타입별 확장 — 없으면 null).
const EntityRemapPlacementHook* FindPlacementRemap(void* user, TypeId type) noexcept {
    const auto* remap = static_cast<const DuplicateRemap*>(user);
    return static_cast<const EntityRemapPlacementHook*>(
        remap->table->FindExtension(type, LevelPlacementRemapExtension));
}

// 원본 레벨이 연 Hard 의존 대표 객체를 AssetId로 찾는다(없으면 NotFound).
Result<ObjectHandle> FindDuplicateAsset(void* user, AssetId asset) noexcept {
    const auto* remap = static_cast<const DuplicateRemap*>(user);
    const Span<const DuplicateAsset> assets = remap->assets.View();
    usize low = 0;
    usize high = assets.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (level_entity_order::Less(assets[middle].id.value, asset.value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < assets.Size() && assets[low].id == asset) {
        return Result<ObjectHandle>::Success(assets[low].object);
    }

    return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
}

// 레벨 복제 계산이 읽는 원본 칸이다(복제·기록 hook이 같이 쓴다 — 쓰기 없음, Prefab 16.39.2절 G9
// PA1f3c2).
struct LevelCopySource {
    explicit LevelCopySource(Allocator& allocator) noexcept
        : types(allocator), subobjects(allocator), rows(allocator), componentData(allocator),
          references(allocator), descriptors(allocator), embeddedLevels(allocator),
          standaloneLevels(allocator) {
    }

    BulkDataRef body{};
    AssetId original{};
    // 원본에 조명 자료나 HLOD 자료가 있는지다(복제는 사본 칸을 비운다 — Docs/Design/Ignis
    // 14.6.7절, Docs/Design/Hlod 2.4절).
    bool hasBakedData = false;
    uint32 objectCount = 0;
    Array<WorldBodyType> types;
    Array<WorldBodySubobject> subobjects;
    // entityLevels 행 사본이다((high, low) 정렬 — 복제 hook이 묶음 레벨 행의 entity를 바꾼다).
    Array<LevelEntityLevel> rows;
    // componentData 행 사본이다(복제 hook이 entity를 사본 값으로 바꾼다 — 07-ComponentData.ko.md
    // 7.7절).
    Array<LevelComponentData> componentData;
    Array<ObjectHandle> references;
    // 스트리밍 기술자 행 사본이다(복제 hook이 entity·references를 사본 값으로 바꾼다).
    Array<StreamingActorDescriptor> descriptors;
    // 레벨 인스턴스 행 사본이다(복제 hook이 entity와 묶음 레벨 id를 사본 값으로 바꾼다).
    Array<LevelInstanceRow> embeddedLevels;
    Array<LevelInstanceRow> standaloneLevels;
};

// 원본 레벨 대표 칸을 out에 옮긴다. withRows가 거짓이면 행은 옮기지 않는다(기록 hook — 행을 쓰지
// 않는다). 오류: 객체 접근 오류, 에디터 본문이 아닌 codec Unsupported, 할당 실패.
Result<void> ReadLevelCopySource(const AssetTypeHookContext& context, bool withRows,
                                 LevelCopySource& out) noexcept {
    auto asset = context.registry.Resolve<LevelAsset>(context.access, context.object);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto value = asset.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const LevelAsset& level = *value.Value();
    // 에디터 본문은 패키지 bulk codec이 압축한다(본문 codec None — 2.6절).
    if (level.bodyCodec != WorldBodyCodec::None) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    out.body = level.body;
    out.original = level.Id();
    out.hasBakedData = !level.lightingData.IsNull() || !level.hlodData.IsNull();
    out.objectCount = level.objectCount;
    Array<LevelEntityLevel> rows(level.entityLevels.GetAllocator());
    if (!out.types.TryAppend(level.bodyTypes.View()) ||
        !out.subobjects.TryAppend(level.bodySubobjects.View()) ||
        !out.references.TryAppend(level.assetReferences.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!withRows) {
        return Result<void>::Success();
    }

    if (!rows.TryReserve(level.entityLevels.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const LevelEntityLevel& row : level.entityLevels) {
        LevelEntityLevel copy(rows.GetAllocator());
        copy.entity = row.entity;
        if (auto assigned = copy.level.TryAssign(row.level); !assigned) {
            return assigned;
        }

        (void)rows.TryPushBack(Move(copy));
    }

    out.rows = Move(rows);
#if ROCKS_WITH_EDITOR_DATA
    if (auto copied = CopyStreamingDescriptors(level.streamingDescriptors.View(), out.descriptors);
        !copied) {
        return copied;
    }

    if (auto copied = out.embeddedLevels.TryAppend(level.embeddedLevels.View()); !copied) {
        return copied;
    }

    if (auto copied = out.standaloneLevels.TryAppend(level.standaloneLevels.View()); !copied) {
        return copied;
    }
#endif

    return level_detail::CopyLevelComponentRows(level.componentData.View(), out.componentData);
}

// 임시 Registry에 올린 레벨 본문 사본에 하는 일이다(user는 부르는 쪽 문맥). stage는 해석한 본문,
// root는 Commit한 Level이다. 오류는 WithLevelCopy가 그대로 돌려준다.
using LevelCopyWork = Result<void> (*)(void* user, ObjectRegistry& temporary,
                                       const ObjectAccessContext& access, WorldBodyStage& stage,
                                       ObjectHandle root) noexcept;

// 본문 bytes를 정책 없는 새 임시 Registry에 올리고(Sparks runtime 묶기 → BeginLevelBody →
// ValidateWorldBody → CommitLevelBody — Editor 구성) work를 부른 뒤 닫는다(Shutdown → runtime
// 풀기, 그 사이에 return이 없다 — 03-SaveLoad.ko.md 3.7절 LP8a). 복제·기록·제자리 문구 재발급이
// 같이 쓴다. use는 로그에 쓰는 이름이다. 오류: 묶기·본문 해석·work·닫기의 첫 오류.
Result<void> WithLevelCopy(const AssetTypeHookContext& context, const LevelCopySource& source,
                           Span<const uint8> bytes, StringView use, LevelCopyWork work,
                           void* user) noexcept {
    Allocator& allocator = context.registry.ObjectAllocator();
    ErrorCode error = ErrorCode::None;
    RegistryOptions options;
    options.names = context.registry.Names();
    ObjectRegistry temporary(allocator, context.types, NewLevelRegistryContext, options);
    const ObjectAccessContext access = temporary.OwnerAccess();
    // Sparks 클래스 객체를 만들 수 있게 runtime을 묶는다(03-SaveLoad.ko.md 3.7절 LP8a).
    WorldBodyRegistryBinding binding("Level", source.original.value, use);
    if (auto bindResult = binding.Bind(temporary); !bindResult) {
        error = bindResult.Error();
    }

    if (error == ErrorCode::None) {
        WorldBodyLoadOptions load;
        load.configuration = ClassDefaultsConfiguration::Editor;
        load.keepUnresolvedEventBindings = true;
        auto stage =
            BeginLevelBody(allocator, temporary, context.types, access, bytes,
                           WorldBodyTables{source.types.View(), source.subobjects.View()}, load);
        if (!stage) {
            error = stage.Error();
        } else if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            error = valid.Error();
        } else {
            ConstructionContext transaction(temporary, access);
            auto root = CommitLevelBody(*stage.Value(), transaction, {});
            if (!root) {
                error = root.Error();
            } else if (auto done =
                           work(user, temporary, access, *stage.Value(), root.Value().Handle());
                       !done) {
                error = done.Error();
            }
        }
    }

    auto closed = temporary.Shutdown(access);
    if (!closed && error == ErrorCode::None) {
        error = closed.Error();
    }

    binding.Release(closed.IsOk());

    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    return Result<void>::Success();
}

// RemapLevelCopy가 임시 Registry에서 하는 일의 문맥이다.
struct LevelCopyRemapWork {
    const AssetTypeHookContext* context = nullptr;
    DuplicateRemap* remap = nullptr;
    EntityRemapAssets* assets = nullptr;
    Span<const EntityRemap> crossLevel{};
    LevelBodyEncodeResult* encoded = nullptr;
    Array<EntityRemap>* issued = nullptr;
};

// Entity ID를 다시 매기고 encoded가 있으면 다시 인코딩한다(RemapLevelCopy — LevelCopyWork).
Result<void> RemapLevelCopyWork(void* user, ObjectRegistry& temporary,
                                const ObjectAccessContext& access, WorldBodyStage& stage,
                                ObjectHandle root) noexcept {
    auto* work = static_cast<LevelCopyRemapWork*>(user);
    const AssetTypeHookContext& context = *work->context;
    EntityRemapCallbacks callbacks;
    callbacks.issue = &IssueDuplicatedEntity;
    callbacks.issueInstance = &IssueDuplicatedPlacement;
    callbacks.placement = &FindPlacementRemap;
    callbacks.deriveExpanded = work->crossLevel.IsEmpty() ? nullptr : &AddCrossLevelRemaps;
    callbacks.assets = work->assets;
    callbacks.user = work->remap;
    if (auto remapped = RemapEntities(temporary, context.types, access, stage.Nodes(), callbacks,
                                      *work->issued);
        !remapped) {
        return remapped;
    }

    if (work->encoded == nullptr) {
        return Result<void>::Success();
    }

    return EncodeLevelBody(context.registry.ObjectAllocator(), temporary, context.types, access,
                           root, LevelSaveConfig::Editor, *work->encoded,
                           WorldBodyRewrite{work->remap->soft, context.asset});
}

// 원본 본문 bytes를 정책 없는 임시 Registry로 해석해 Entity ID를 다시 매긴다(World RemapEntities —
// 같은 Level SoftEntityId 값도, 쓰기 없음 — 복제·기록 hook이 같이 쓴다). crossLevel(from 정렬)은
// 더할 다른 레벨 값 대응이다. encoded가 null이 아니면 다시 매긴 본문을 Editor 구성으로 다시
// 인코딩한다 (Soft 값은 묶음 표, 평범한 복제는 원본 → 사본 하나). issued에 Entity 대응표를
// 담는다(from 정렬). 모르는 타입은 건너뛰지 않는다(복제가 데이터를 잃지 않게 — NotFound).
Result<void> RemapLevelCopy(const AssetTypeHookContext& context, const LevelCopySource& source,
                            Span<const uint8> bytes, Span<const EntityRemap> crossLevel,
                            LevelBodyEncodeResult* encoded, Array<EntityRemap>& issued) noexcept {
    ObjectRegistry& registry = context.registry;
    Allocator& allocator = registry.ObjectAllocator();
    // 배치 hook의 원형 조회 표(Prefab 14.9절): 원본 레벨이 연 Hard 의존 대표 객체(못 연 의존은 null
    // 칸 — 표에 없다. 묶음 복제에서 그 대상이 묶음 prefab이면 배치 hook이 원형을 못 찾아 실패한다 —
    // Prefab 16.39.2절 G9 PA1f3c1).
    // 원본 자신을 가리키는 Soft 값은 사본 id로 쓴다(평범한 복제 — 원소 하나인 표). 묶음 복제는
    // 묶음 표 전체다.
    const PackageAssetRemap selfRewrite[] = {{source.original, context.asset}};
    DuplicateRemap remap(allocator);
    remap.fresh = context.asset;
    remap.table = &context.table;
    remap.soft = context.group != nullptr ? context.group->Table()
                                          : Span<const PackageAssetRemap>(selfRewrite);
    remap.crossLevel = crossLevel;
    for (const ObjectHandle reference : source.references) {
        if (reference.IsNull()) {
            continue;
        }

        auto asset = registry.Resolve<Asset>(context.access, reference);
        if (!asset) {
            // 대표 에셋이 아닌 import(있을 수 없다)는 표에 넣지 않는다.
            if (asset.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(asset.Error());
        }

        auto pointer = asset.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        const AssetId target = pointer.Value()->Id();
        if (!remap.assets.TryPushBack(DuplicateAsset{target, reference})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    algo::Sort(remap.assets.View(), &DuplicateAssetLess);
    EntityRemapAssets assets;
    assets.registry = &registry;
    assets.access = &context.access;
    assets.find = &FindDuplicateAsset;
    assets.softAsset = &RemapDuplicateSoftAsset;
    assets.user = &remap;
    // 배치 override payload의 에셋 문구를 사본 id에서 파생한 id로 바꾼다(4.2절 LZ5c2a2 — 기록
    // hook도 같은 값이다).
    assets.textCopy = context.asset;
    // 묶음 복제면 배치 hook이 묶음 prefab 사본의 기록을 따른다(Prefab 16.39.2절 G9 PA1f3c1).
    assets.group = context.group;

    LevelCopyRemapWork work{&context, &remap, &assets, crossLevel, encoded, &issued};
    return WithLevelCopy(context, source, bytes, "duplication", &RemapLevelCopyWork, &work);
}

// 대응표(from (high, low) 정렬)에서 value의 대응이다(없으면 null).
const EntityRemap* FindLevelCopyRemap(Span<const EntityRemap> table, const Guid& value) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (level_entity_order::Less(table[middle].from, value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < table.Size() && table[low].from == value ? &table[low] : nullptr;
}

bool LevelCopyRemapLess(const EntityRemap& left, const EntityRemap& right) noexcept {
    return level_entity_order::Less(left.from, right.from);
}

bool LevelCopyRowLess(const LevelEntityLevel& left, const LevelEntityLevel& right) noexcept {
    return level_entity_order::Less(left.entity, right.entity);
}

// 다른 레벨 값 대응(from 정렬)을 out에 모으고 묶음 레벨 행의 entity를 그 대응으로 바꾼다(Prefab
// 16.39.2절 G9 PA1f3c2 리뷰 반영). 대응은 묶음의 다른 레벨(original 아닌 LevelAsset 원본) 기록을
// 합친 표다 — 저장이 행을 만들지 않는 값(배치 override payload 안 다른 레벨 값)도 바뀌게 행이 아닌
// 묶음으로 정한다. 지우기 대응은 뺀다. 행은 행 레벨이 묶음에 있고 자기 레벨이 아닐 때만 바꾸고(자기
// 행은 지역 대응이 바꾼다), 표에 없는 entity(지워진 Actor — 낡은 행)는 그대로다. changed에 바꾼 행
// 수를 담는다. 오류: 원본 찾기·타입·기록 오류(Error 로그), 두 레벨이 같은 Entity를 가짐
// InvalidArgument(Error 로그), 할당 실패.
Result<void> CollectCrossLevelRemaps(const AssetTypeHookContext& context, AssetId original,
                                     Array<LevelEntityLevel>& rows, Array<EntityRemap>& out,
                                     usize& changed) noexcept {
    changed = 0;
    if (context.group == nullptr) {
        return Result<void>::Success();
    }

    AssetDuplicateGroup& group = *context.group;
    for (const PackageAssetRemap& entry : group.Table()) {
        if (entry.from == original) {
            continue;
        }

        auto source = group.Source(entry.from);
        if (!source) {
            Log::Error(LogLevelDuplicate,
                       "Duplicate {Copy} could not find the open group source {Source} to look "
                       "for cross-level entity references: {Error}",
                       context.asset.value, entry.from.value, ErrorCodeName(source.Error()));
            return Result<void>::Failure(source.Error());
        }

        auto level = context.registry.Resolve<LevelAsset>(context.access, source.Value());
        if (!level) {
            // 레벨이 아닌 원본(prefab·일반 에셋)은 다른 레벨 값의 대상이 아니다.
            if (level.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            Log::Error(LogLevelDuplicate,
                       "Duplicate {Copy} could not read the group source {Source} to look for "
                       "cross-level entity references: {Error}",
                       context.asset.value, entry.from.value, ErrorCodeName(level.Error()));
            return Result<void>::Failure(level.Error());
        }

        auto found = group.Record(entry.from, LevelDuplicateRecordKind);
        if (!found) {
            Log::Error(LogLevelDuplicate,
                       "Duplicate {Copy} could not read the group record of level {Target} for "
                       "its cross-level entity references: {Error}",
                       context.asset.value, entry.from.value, ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        const auto& record = static_cast<const LevelDuplicateRecord&>(*found.Value());
        if (!out.TryReserve(out.Size() + record.entities.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const EntityRemap& pair : record.entities) {
            if (pair.to != Guid{}) {
                (void)out.TryPushBack(pair);
            }
        }
    }

    algo::Sort(out.View(), &LevelCopyRemapLess);
    for (usize index = 1; index < out.Size(); ++index) {
        if (out[index - 1].from == out[index].from) {
            Log::Error(LogLevelDuplicate,
                       "Duplicate {Copy} found entity {High}:{Low} in two levels of the group; "
                       "its cross-level references cannot be mapped to one copy",
                       context.asset.value, out[index].from.high, out[index].from.low);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (LevelEntityLevel& row : rows) {
        if (row.level.asset == original || group.CopyOf(row.level.asset).IsNull()) {
            continue;
        }

        const EntityRemap* mapped = FindLevelCopyRemap(out.View(), row.entity);
        if (mapped == nullptr) {
            continue;
        }

        row.entity = mapped->to;
        ++changed;
    }

    return Result<void>::Success();
}

// 레벨 사본의 entityLevels 칸이다(묶음 레벨 행의 entity를 바꾼 표 — Prefab 16.39.2절 G9 PA1f3c2).
// Write·Restore가 원본 대표 칸과 맞바꾼다(할당 없음 — Restore가 실패하지 않게).
class LevelDuplicateFields final : public AssetDuplicateFields {
public:
    explicit LevelDuplicateFields(Allocator& allocator) noexcept
        : entityLevels(allocator), componentData(allocator), streamingDescriptors(allocator),
          embeddedLevels(allocator), standaloneLevels(allocator), lightingData(allocator),
          hlodData(allocator) {
    }

    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle asset) noexcept override {
        return SwapWithAsset(registry, access, asset);
    }

    void Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                 ObjectHandle asset) noexcept override {
        // 되돌리지 못하면 원본 메모리에 사본 칸이 남아 다음 저장이 원본을 덮는다 — 계약 위반이다.
        if (auto swapped = SwapWithAsset(registry, access, asset); !swapped) {
            Log::Error(LogLevelDuplicate,
                       "Level duplicate could not restore the original level fields after writing "
                       "the copy: {Error}",
                       ErrorCodeName(swapped.Error()));
            platform::Fatal("Level duplicate left copy fields on the original level");
        }
    }

    Array<LevelEntityLevel> entityLevels;
    Array<LevelComponentData> componentData;
    Array<StreamingActorDescriptor> streamingDescriptors;
    Array<LevelInstanceRow> embeddedLevels;
    Array<LevelInstanceRow> standaloneLevels;
    // 사본의 조명 자료다(늘 비어 있다 — 다른 레벨의 자료를 공유하지 않는다, Entity Guid도 다시
    // 매겨져 맞지 않는다: Docs/Design/Ignis 14.6.7절).
    SoftObjectRef<LevelLightingData> lightingData;
    // 사본의 HLOD 자료다(늘 비어 있다 — 자료의 id가 원본 레벨의 것이다: Docs/Design/Hlod 2.4절).
    SoftObjectRef<LevelHlodData> hlodData;

private:
    // 칸을 asset과 맞바꾼다. asset을 쓰기로 얻지 못하면 아무것도 바꾸지 않는다.
    Result<void> SwapWithAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle asset) noexcept {
        auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        Array<LevelEntityLevel> held = Move(pointer.Value()->entityLevels);
        pointer.Value()->entityLevels = Move(entityLevels);
        entityLevels = Move(held);
        Array<LevelComponentData> heldData = Move(pointer.Value()->componentData);
        pointer.Value()->componentData = Move(componentData);
        componentData = Move(heldData);
#if ROCKS_WITH_EDITOR_DATA
        Array<StreamingActorDescriptor> heldRows = Move(pointer.Value()->streamingDescriptors);
        pointer.Value()->streamingDescriptors = Move(streamingDescriptors);
        streamingDescriptors = Move(heldRows);
        Array<LevelInstanceRow> heldLevels = Move(pointer.Value()->embeddedLevels);
        pointer.Value()->embeddedLevels = Move(embeddedLevels);
        embeddedLevels = Move(heldLevels);
        heldLevels = Move(pointer.Value()->standaloneLevels);
        pointer.Value()->standaloneLevels = Move(standaloneLevels);
        standaloneLevels = Move(heldLevels);
#endif
        SoftObjectRef<LevelLightingData> heldLighting = Move(pointer.Value()->lightingData);
        pointer.Value()->lightingData = Move(lightingData);
        lightingData = Move(heldLighting);
        SoftObjectRef<LevelHlodData> heldHlod = Move(pointer.Value()->hlodData);
        pointer.Value()->hlodData = Move(hlodData);
        hlodData = Move(heldHlod);
        return Result<void>::Success();
    }
};

// 원본 기술자 행의 entity·references를 사본 값으로 바꾸고 다시 정렬한다(Docs/Design/WorldStreaming
// 2.5절). Actor는 본문의 entityGuid와, 배치는 본문의 인스턴스 Guid와 같은 변환이다. 참조는 가리키는
// 행의 종류로 변환을 고른다(없는 행을 가리키는 값은 낡은 행이라 버린다). 함께 복제한 층 에셋은
// group 표(없으면 빈 표)의 사본 id로 바꾼다 — AssetId 칸은 writer가 바꾸지 않는다. 오류: 할당 실패.
Result<void> RemapCopyDescriptors(AssetId original, AssetId fresh,
                                  Span<const PackageAssetRemap> group,
                                  Array<StreamingActorDescriptor>& rows) noexcept {
    HashMap<Guid, Guid> renamed(rows.GetAllocator());
    for (StreamingActorDescriptor& row : rows) {
        const Guid to = row.kind == StreamingDescriptorKind::Placement
                            ? DuplicatedPlacementGuid(fresh, row.entity)
                            : DuplicatedEntityGuid(fresh, row.entity);
        if (auto inserted = renamed.InsertOrAssign(row.entity, to); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        row.entity = to;
    }

    usize dropped = 0;
    for (StreamingActorDescriptor& row : rows) {
        usize kept = 0;
        for (const Guid& reference : row.references) {
            if (const Guid* to = renamed.Find(reference)) {
                row.references[kept] = *to;
                ++kept;
            }
        }

        dropped += row.references.Size() - kept;
        if (auto trimmed = row.references.TryResize(kept); !trimmed) {
            return trimmed;
        }

        algo::Sort(row.references.View(), &level_entity_order::Less);
        for (AssetId& layer : row.worldLayers) {
            layer = RemapPackageAssetId(group, layer);
        }

        algo::Sort(row.worldLayers.View(), &AssetOrderLess);
    }

    algo::Sort(rows.View(), &StreamingDescriptorLess);
    if (dropped != 0) {
        Log::Warning(LogLevelDuplicate,
                     "Duplicate of level {Level} dropped {Count} streaming references to rows "
                     "that do not exist; save the original level again",
                     original.value, dropped);
    }

    return Result<void>::Success();
}

// LevelAsset 복제 hook이다(4.2절 LP7): 원본 본문을 다시 매기고(RemapLevelCopy) 원본 자신·묶음을
// 가리키는 Soft 값을 사본 id로 바꿔 다시 인코딩한 뒤 사본의 본문 bulk를 바꾼다. 묶음 복제면 묶음의
// 다른 레벨 Entity를 가리키는 값을 그 레벨 사본의 Entity로 바꾸고 바꾼 entityLevels를 사본 칸으로
// 준다(Prefab 16.39.2절 G9 PA1f3c2). 원본 패키지·메모리 객체는 바뀌지 않는다.
Result<void> DuplicateLevel(const AssetTypeHookContext& context,
                            AssetDuplicateSink& sink) noexcept {
    Allocator& allocator = context.registry.ObjectAllocator();
    LevelCopySource source(allocator);
    if (auto read = ReadLevelCopySource(context, true, source); !read) {
        return read;
    }

    Array<EntityRemap> crossLevel(allocator);
    usize changedRows = 0;
    if (auto mapped =
            CollectCrossLevelRemaps(context, source.original, source.rows, crossLevel, changedRows);
        !mapped) {
        return mapped;
    }

    auto bytes = sink.ReadBulk(source.body);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    LevelBodyEncodeResult encoded(allocator);
    // 다시 매긴 Entity 대응표다(미해결 경고에서 펼친 노드 파생 값을 같은 Level 값으로 센다).
    Array<EntityRemap> issued(allocator);
    if (auto remapped =
            RemapLevelCopy(context, source, bytes.Value(), crossLevel.View(), &encoded, issued);
        !remapped) {
        return remapped;
    }

    // 클래스 배치·기본값이 저장 뒤 바뀌었으면 다시 인코딩한 본문(새 선언 subobject 노드·새 지문)과
    // 원본에서 옮기는 표가 어긋나 사본이 열리지 않는다. 원본을 먼저 다시 저장하게 한다.
    if (!SameTables(encoded.description, source.types.View(), source.subobjects.View(),
                    source.objectCount)) {
        Log::Error(LogLevelDuplicate,
                   "Level {Level} was saved with class layouts or defaults that changed since; "
                   "save it again before duplicating it",
                   source.original.value);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 바꾼 행은 entity 순으로 다시 정렬한다. 겹침은 행 표가 이미 어긋난 데이터다.
    if (changedRows != 0) {
        algo::Sort(source.rows.View(), &LevelCopyRowLess);
        for (usize index = 1; index < source.rows.Size(); ++index) {
            if (source.rows[index - 1].entity == source.rows[index].entity) {
                Log::Error(LogLevelDuplicate,
                           "Duplicate {Copy} of level {Level} maps two cross-level entity "
                           "references to entity {High}:{Low}",
                           context.asset.value, source.original.value,
                           source.rows[index].entity.high, source.rows[index].entity.low);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    // 사본 Actor도 아니고 entityLevels 행도 없는 값(지워진 같은 Level Actor·대상 레벨을 모르는 다른
    // Level 값)은 옛 값으로 남는다 — 경고(값 수, 4.2절 한계). 다시 매긴 값(펼친 노드 파생 값 —
    // 임시 Registry에는 펼친 Actor가 없어 인코딩이 다른 Level 값으로 낸다)은 같은 Level 값이다.
    Array<Guid> rowEntities(allocator);
    Array<Guid> remapped(allocator);
    if (!rowEntities.TryReserve(source.rows.Size()) || !remapped.TryReserve(issued.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const LevelEntityLevel& row : source.rows) {
        (void)rowEntities.TryPushBack(row.entity);
    }

    for (const EntityRemap& entry : issued) {
        (void)remapped.TryPushBack(entry.to);
    }

    algo::Sort(remapped.View(), &level_entity_order::Less);
    uint64 unresolved = 0;
    for (const Guid& entity : encoded.crossLevelEntities) {
        if (!level_entity_order::Contains(rowEntities.View(), entity) &&
            !level_entity_order::Contains(remapped.View(), entity)) {
            ++unresolved;
        }
    }

    if (auto replaced = sink.ReplaceBulk(source.body, Move(encoded.bytes)); !replaced) {
        return replaced;
    }

    // componentData 행의 entity는 본문 Actor와 같은 변환으로 바꾸고 다시
    // 정렬한다(07-ComponentData.ko.md 7.7절 — subPath·byte는 그대로, bulk는 writer가 원본에서
    // 옮긴다).
    for (LevelComponentData& row : source.componentData) {
        row.entity = DeriveGuid(World::DuplicatedEntityDomain, context.asset.value, row.entity);
    }

    algo::Sort(source.componentData.View(), &LevelComponentDataLess);
    const Span<const PackageAssetRemap> group =
        context.group != nullptr ? context.group->Table() : Span<const PackageAssetRemap>{};
    // 배치가 펼친 인스턴스 행의 entity는 배치 행과 같은 변환이다(원본 행을 바꾸기 전에 본다).
    HashSet<Guid, SeededHash<Guid>> placed(allocator);
    for (const StreamingActorDescriptor& row : source.descriptors) {
        if (row.kind == StreamingDescriptorKind::Placement) {
            if (auto added = placed.Add(row.entity); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    const auto copiedLevel = [&](AssetId level) noexcept {
        return level == source.original ? context.asset : RemapPackageAssetId(group, level);
    };
    for (LevelInstanceRow& row : source.standaloneLevels) {
        row.entity = placed.Contains(row.entity)
                         ? DuplicatedPlacementGuid(context.asset, row.entity)
                         : DuplicatedEntityGuid(context.asset, row.entity);
        row.level = copiedLevel(row.level);
    }

    algo::Sort(source.standaloneLevels.View(), &level_detail::StandaloneLevelRowLess);
    if (auto mapped =
            RemapCopyDescriptors(source.original, context.asset, group, source.descriptors);
        !mapped) {
        return mapped;
    }

    // 본문의 레벨 인스턴스 Actor가 사본 entityGuid를 갖고, 함께 복제한 레벨과 사본 자신을 사본 id로
    // 가리키므로 같게 바꾼다.
    for (LevelInstanceRow& embedded : source.embeddedLevels) {
        embedded.entity = DuplicatedEntityGuid(context.asset, embedded.entity);
        embedded.level = copiedLevel(embedded.level);
    }

    algo::Sort(source.embeddedLevels.View(), &level_detail::LevelInstanceRowLess);

    // 행 level은 원본 값이다 — writer가 묶음 표로 사본 id를 쓴다.
    if (changedRows != 0 || !source.componentData.IsEmpty() || !source.descriptors.IsEmpty() ||
        !source.embeddedLevels.IsEmpty() || !source.standaloneLevels.IsEmpty() ||
        source.hasBakedData) {
        auto fields = UniquePtr<LevelDuplicateFields>::TryMake(allocator, allocator);
        if (!fields) {
            return Result<void>::Failure(fields.Error());
        }

        fields.Value()->entityLevels = Move(source.rows);
        fields.Value()->componentData = Move(source.componentData);
        fields.Value()->streamingDescriptors = Move(source.descriptors);
        fields.Value()->embeddedLevels = Move(source.embeddedLevels);
        fields.Value()->standaloneLevels = Move(source.standaloneLevels);
        if (auto given = sink.ReplaceFields(UniquePtr<AssetDuplicateFields>(Move(fields.Value())));
            !given) {
            return given;
        }
    }

    if (unresolved == 0) {
        return Result<void>::Success();
    }

    Log::Warning(LogLevelDuplicate,
                 "Duplicate {Copy} of level {Level} keeps {Count} entity references whose target "
                 "is neither in the copy nor in a known level; they may resolve to actors of the "
                 "original level",
                 context.asset.value, source.original.value, unresolved);
    return sink.Warn(AssetDiagnosticCode::UnresolvedEntityReference, unresolved);
}

// ReissueLevelTexts가 임시 Registry에서 하는 일의 문맥이다.
struct LevelTextReissueWork {
    const AssetTypeHookContext* context = nullptr;
    Span<const Guid> chosen{};
    LevelBodyEncodeResult* encoded = nullptr;
    // 원본 본문이 숫자 struct 배열을 묶었는지다. 새 본문도 같은 형식으로 쓴다.
    bool packStructArrays = true;
};

// 배치 원소 타입의 hook이다(제자리 문구 재발급 — user는 LevelTextReissueWork, 없으면 null).
const EntityRemapPlacementHook* FindPlacementTextHook(void* user, TypeId type) noexcept {
    const auto* work = static_cast<const LevelTextReissueWork*>(user);
    return static_cast<const EntityRemapPlacementHook*>(
        work->context->table.FindExtension(type, LevelPlacementRemapExtension));
}

// 배치 payload와 본문의 고른 문구 id를 바꿔 다시 인코딩한다(ReissueLevelTexts — LevelCopyWork).
Result<void> ReissueLevelTextsWork(void* user, ObjectRegistry& temporary,
                                   const ObjectAccessContext& access, WorldBodyStage&,
                                   ObjectHandle root) noexcept {
    auto* work = static_cast<LevelTextReissueWork*>(user);
    const AssetTypeHookContext& context = *work->context;
    if (auto texts = RewriteLevelPlacementTextIds(temporary, access, root, &FindPlacementTextHook,
                                                  work, context.asset, work->chosen);
        !texts) {
        return Result<void>::Failure(texts.Error());
    }

    return EncodeLevelBody(context.registry.ObjectAllocator(), temporary, context.types, access,
                           root, LevelSaveConfig::Editor, *work->encoded,
                           WorldBodyRewrite{{}, context.asset, work->chosen}, nullptr, {},
                           work->packStructArrays);
}

// LevelAsset 제자리 문구 재발급 hook이다(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현 규칙" —
// text-fix-ids `--apply`). 본문을 임시 Registry에 올려 배치 override payload의 고른 id를 바꾸고
// (RewriteLevelPlacementTextIds), 본문을 자기 id와 고른 id로 다시 인코딩해(WorldBodyRewrite
// textIds) 본문 bulk를 바꾼다. 본문의 배열 형식(묶음 전 버전 3)은 원본을 따른다. Entity·instance
// Guid·Soft 값·행은 그대로다. 다시 인코딩한 byte가 원본과 같으면(고른 id가 본문에 없음) 바꾸지
// 않는다. 오류: 본문 읽기·해석·인코딩 오류, 클래스 배치가 저장 뒤 바뀜 Unsupported(Error 로그 —
// 먼저 다시 저장), 할당 실패.
Result<void> ReissueLevelTexts(const AssetTypeHookContext& context, Span<const Guid> chosen,
                               AssetDuplicateSink& sink) noexcept {
    Allocator& allocator = context.registry.ObjectAllocator();
    LevelCopySource source(allocator);
    if (auto read = ReadLevelCopySource(context, false, source); !read) {
        return read;
    }

    auto bytes = sink.ReadBulk(source.body);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    auto version = ReadGraphFormatVersion(bytes.Value());
    if (!version) {
        return Result<void>::Failure(version.Error());
    }

    LevelBodyEncodeResult encoded(allocator);
    LevelTextReissueWork work{&context, chosen, &encoded,
                              version.Value() >= PackedObjectGraphFormatVersion};
    if (auto done = WithLevelCopy(context, source, bytes.Value(), "text reissue",
                                  &ReissueLevelTextsWork, &work);
        !done) {
        return done;
    }

    if (!SameTables(encoded.description, source.types.View(), source.subobjects.View(),
                    source.objectCount)) {
        Log::Error(LogLevelDuplicate,
                   "Level {Level} was saved with class layouts or defaults that changed since; "
                   "save it again before giving its asset texts new ids",
                   source.original.value);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 다시 인코딩한 byte가 같으면 고른 id가 본문에 없다(파일을 다시 쓰지 않는다).
    const Span<const uint8> fresh = encoded.bytes.View();
    if (fresh.Size() == bytes.Value().Size() &&
        platform::MemoryEquals(fresh.Data(), bytes.Value().Data(), fresh.Size())) {
        return Result<void>::Success();
    }

    return sink.ReplaceBulk(source.body, Move(encoded.bytes));
}

// LevelAsset 묶음 복제 기록 hook이다(Prefab 16.39.2절 G9 PA1f3c2): 복제 hook과 같은 다시 매기기로
// Entity 대응을 센다(다시 인코딩·쓰기 없음, 다른 레벨 값 대응 없음 — 레벨 기록끼리 서로 찾지
// 않는다). 본문은 묶음의 원본 bulk 읽기로 읽는다. 오류: 모르는 kind NotFound, 묶음 없음
// InvalidArgument(Error 로그), 계산 오류(Error 로그), 할당 실패.
Result<UniquePtr<AssetDuplicateRecord>>
MakeLevelDuplicateRecord(const AssetTypeHookContext& context, Guid kind) noexcept {
    using Out = UniquePtr<AssetDuplicateRecord>;
    if (!(kind == LevelDuplicateRecordKind)) {
        return Result<Out>::Failure(ErrorCode::NotFound);
    }

    if (context.group == nullptr) {
        Log::Error(LogLevelDuplicate,
                   "Level duplicate record for copy {Copy} was requested without a group",
                   context.asset.value);
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = context.registry.ObjectAllocator();
    LevelCopySource source(allocator);
    Array<EntityRemap> issued(allocator);
    ErrorCode error = ErrorCode::None;
    if (auto read = ReadLevelCopySource(context, false, source); !read) {
        error = read.Error();
    } else if (auto bytes = context.group->ReadSourceBulk(source.original, source.body); !bytes) {
        error = bytes.Error();
    } else if (auto remapped = RemapLevelCopy(context, source, bytes.Value(), {}, nullptr, issued);
               !remapped) {
        error = remapped.Error();
    }

    // 묶음 Record는 hook 오류를 로그하지 않고 sink 진단도 없으므로 여기서 남긴다.
    if (error != ErrorCode::None) {
        Log::Error(LogLevelDuplicate, "Level duplicate record for copy {Copy} failed: {Error}",
                   context.asset.value, ErrorCodeName(error));
        return Result<Out>::Failure(error);
    }

    auto record = UniquePtr<LevelDuplicateRecord>::TryMake(allocator, allocator);
    if (!record) {
        return Result<Out>::Failure(record.Error());
    }

    record.Value()->entities = Move(issued);
    return Result<Out>::Success(Out(Move(record.Value())));
}

} // namespace

Result<AssetTypeHookRegistration>
RegisterLevelPlacementRemap(AssetTypeHookTable& table, TypeId elementType,
                            const EntityRemapPlacementHook& hook) noexcept {
    if (elementType == TypeId{} || hook.instance == nullptr || hook.derive == nullptr ||
        hook.apply == nullptr) {
        return Result<AssetTypeHookRegistration>::Failure(ErrorCode::InvalidArgument);
    }

    AssetTypeHooks hooks;
    hooks.extension = &hook;
    hooks.extensionKind = LevelPlacementRemapExtension;
    return table.Register(elementType, hooks);
}

Result<AssetTypeHookRegistration> RegisterLevelAssetHooks(AssetTypeHookTable& table) noexcept {
    AssetTypeHooks hooks;
    hooks.tags = &LevelTags;
    hooks.duplicate = &DuplicateLevel;
    hooks.duplicateRecord = &MakeLevelDuplicateRecord;
    hooks.reissueTexts = &ReissueLevelTexts;
    hooks.valueGraphRepresentative = true;
    return table.Register(GeneratedType<LevelAsset>::Id(), hooks);
}

WorldBodyReferenceRules LevelReferenceRules(AssetId self) noexcept {
    static const TypeId representatives[] = {GeneratedType<LevelAsset>::Id()};
    WorldBodyReferenceRules rules;
    rules.softRepresentatives = representatives;
    rules.self = self;
    return rules;
}

namespace {

// 새 레벨의 본문과 스트리밍 행이다.
struct NewLevelBody {
    explicit NewLevelBody(Allocator& allocator) noexcept
        : encoded(allocator), streamingDescriptors(allocator) {
    }

    LevelBodyEncodeResult encoded;
    Array<StreamingActorDescriptor> streamingDescriptors;
};

// WorldSettings의 스트리밍 행이다. root가 없어 bounds가 비고 늘 읽는다(레벨 저장이 적는 값과 같다 —
// Docs/Design/WorldStreaming 2.5절).
Result<void> DescribeNewLevelSettings(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle settings,
                                      Array<StreamingActorDescriptor>& out) noexcept {
    auto type = registry.AcquireType(access, settings);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto borrowed = registry.Resolve<Actor>(access, settings);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto actor = borrowed.Value().Get();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    StreamingActorDescriptor row(out.GetAllocator());
    row.entity = actor.Value()->GetEntityGuid();
    row.type = type.Value().Id();
    row.spatiallyLoaded = false;
    return out.TryPushBack(Move(row));
}

// 새 레벨의 본문(Level 하나와 그 WorldSettings — 정책 없는 임시 Registry, World 장부 밖, Docs/
// Design/WorldSettings 4.1절)을 인코딩한다.
Result<void> EncodeNewLevelBody(Allocator& allocator, TypeRegistry& types, TypeId worldSettingsType,
                                NewLevelBody& body) noexcept {
    ObjectRegistry temporary(allocator, types, NewLevelRegistryContext);
    const ObjectAccessContext access = temporary.OwnerAccess();
    ErrorCode error = ErrorCode::None;
    {
        auto level = temporary.NewObject<Level>(access, GeneratedType<Level>::Id());
        if (!level) {
            error = level.Error();
        } else if (auto settings = World::AddNewLevelWorldSettings(
                       temporary, access, level.Value().Handle(), worldSettingsType);
                   !settings) {
            error = settings.Error();
        } else if (auto described = DescribeNewLevelSettings(temporary, access, settings.Value(),
                                                             body.streamingDescriptors);
                   !described) {
            error = described.Error();
        } else if (auto made =
                       EncodeLevelBody(allocator, temporary, types, access, level.Value().Handle(),
                                       LevelSaveConfig::Editor, body.encoded);
                   !made) {
            error = made.Error();
        }
    }

    if (auto closed = temporary.Shutdown(access); !closed && error == ErrorCode::None) {
        error = closed.Error();
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

// 인코딩한 본문을 set의 레벨 패키지 id 대표 에셋에 둔다(StageBulk·WriteSaveFields).
Result<void> StageNewLevelBody(EditorPackageSet& set, AssetId id, NewLevelBody& body,
                               AssetDiagnostic* failure) noexcept {
    auto staged = set.StageBulk(id, Move(body.encoded.bytes));
    if (!staged) {
        return Fail<void>(failure, AssetDiagnosticCode::None, staged.Error(), id);
    }

    NewLevelFields fields;
    fields.body = staged.Value();
    fields.description = &body.encoded.description;
    fields.actorCount = body.encoded.actorCount;
    fields.streamingDescriptors = body.streamingDescriptors.View();
    if (auto written = set.WriteSaveFields(id, &WriteNewLevelFields, &fields); !written) {
        return Fail<void>(failure, AssetDiagnosticCode::None, written.Error(), id);
    }

    return Result<void>::Success();
}

} // namespace

Result<ObjectHandle> NewLevelAsset(Allocator& allocator, EditorPackageSet& set, TypeRegistry& types,
                                   const LogicalPath& path, AssetId id, AssetDiagnostic* failure,
                                   TypeId worldSettingsType) noexcept {
    // 인코딩이 실패하면 패키지를 만들지 않는다.
    NewLevelBody body(allocator);
    if (auto made = EncodeNewLevelBody(allocator, types, worldSettingsType, body); !made) {
        return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, made.Error(), id);
    }

    auto package = set.Create(path, GeneratedType<LevelAsset>::Id(), id, failure);
    if (!package) {
        return package;
    }

    AssetId created = id;
    {
        auto representative =
            set.Registry().FindChild(set.Registry().OwnerAccess(), package.Value(), StringView());
        if (!representative) {
            return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, representative.Error(),
                                      id);
        }

        auto asset = set.Registry().Resolve<LevelAsset>(set.Registry().OwnerAccess(),
                                                        representative.Value());
        if (!asset) {
            return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, asset.Error(), id);
        }

        created = asset.Value().Get().Value()->Id();
    }

    if (auto staged = StageNewLevelBody(set, created, body, failure); !staged) {
        return Result<ObjectHandle>::Failure(staged.Error());
    }

    return package;
}

Result<void> FillNewLevelAsset(Allocator& allocator, EditorPackageSet& set, TypeRegistry& types,
                               AssetId id, AssetDiagnostic* failure,
                               TypeId worldSettingsType) noexcept {
    NewLevelBody body(allocator);
    if (auto made = EncodeNewLevelBody(allocator, types, worldSettingsType, body); !made) {
        return Fail<void>(failure, AssetDiagnosticCode::None, made.Error(), id);
    }

    return StageNewLevelBody(set, id, body, failure);
}

} // namespace rocks
