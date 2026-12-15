#include <AssetRuntime/AssetDuplicateGroup.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ConstructionContext.h>
#include <World/EntityRemap.h>
#include <World/Level.generated.h>
#include <World/World.h>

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
    return Result<void>::Success();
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
    // AssetId 순이다.
    Array<DuplicateAsset> assets;
};

// 배치 원소 payload 안 Soft 값의 사본 id다(EntityRemapAssets::softAsset — G5).
AssetId RemapDuplicateSoftAsset(void* user, AssetId asset) noexcept {
    return RemapPackageAssetId(static_cast<const DuplicateRemap*>(user)->soft, asset);
}

// 복제의 Entity ID 새 값이다(4.2절 — DeriveGuid(DuplicatedEntityDomain, 사본 id, 옛 값), 결정적).
Result<Guid> IssueDuplicatedEntity(void* user, Guid old) noexcept {
    return Result<Guid>::Success(DeriveGuid(
        World::DuplicatedEntityDomain, static_cast<const DuplicateRemap*>(user)->fresh.value, old));
}

// 복제의 배치 인스턴스 Guid 새 값이다(Prefab 14.9절 — Entity ID와 다른 도메인).
Result<Guid> IssueDuplicatedPlacement(void* user, Guid old) noexcept {
    return Result<Guid>::Success(DeriveGuid(World::DuplicatedPlacementDomain,
                                            static_cast<const DuplicateRemap*>(user)->fresh.value,
                                            old));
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

// LevelAsset 복제 hook이다(4.2절 LP7): 원본 본문을 정책 없는 임시 Registry로 해석해 Entity ID를
// 다시 매기고(World RemapEntities — 같은 Level SoftEntityId 값도) 원본 자신을 가리키는 Soft 값을
// 사본 id로 바꿔 Editor 구성으로 다시 인코딩한 뒤 사본의 본문 bulk를 바꾼다. 원본 패키지·메모리
// 객체는 바뀌지 않는다. 모르는 타입은 건너뛰지 않는다(복제가 데이터를 잃지 않게 — NotFound).
Result<void> DuplicateLevel(const AssetTypeHookContext& context,
                            AssetDuplicateSink& sink) noexcept {
    ObjectRegistry& registry = context.registry;
    Allocator& allocator = registry.ObjectAllocator();
    BulkDataRef body{};
    AssetId original{};
    Array<WorldBodyType> types(allocator);
    Array<WorldBodySubobject> subobjects(allocator);
    Array<Guid> rowEntities(allocator);
    Array<ObjectHandle> references(allocator);
    uint32 objectCount = 0;
    {
        auto asset = registry.Resolve<LevelAsset>(context.access, context.object);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        auto value = asset.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        // 에디터 본문은 패키지 bulk codec이 압축한다(본문 codec None — 2.6절).
        if (value.Value()->bodyCodec != WorldBodyCodec::None) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        body = value.Value()->body;
        original = value.Value()->Id();
        objectCount = value.Value()->objectCount;
        if (!types.TryAppend(value.Value()->bodyTypes.View()) ||
            !subobjects.TryAppend(value.Value()->bodySubobjects.View()) ||
            !rowEntities.TryReserve(value.Value()->entityLevels.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const LevelEntityLevel& row : value.Value()->entityLevels) {
            (void)rowEntities.TryPushBack(row.entity);
            // 다른 레벨 값의 대상 레벨이 묶음에 있으면 그 레벨 사본의 Entity로 바꿔야 한다 — 레벨
            // 기록(16.39.2절 G9, PA1f3c) 전에는 받지 않는다.
            if (context.group != nullptr && !context.group->CopyOf(row.level.asset).IsNull()) {
                Log::Error(LogLevelDuplicate,
                           "Level {Level} references actors of level {Target}, which is copied "
                           "in the same group; group copies of cross-level references are not "
                           "supported yet",
                           value.Value()->Id().value, row.level.asset.value);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }

        if (!references.TryAppend(value.Value()->assetReferences.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 배치 hook의 원형 조회 표(Prefab 14.9절): 원본 레벨이 연 Hard 의존 대표 객체(못 연 의존은 null
    // 칸 — 표에 없다).
    // 원본 자신을 가리키는 Soft 값은 사본 id로 쓴다(평범한 복제 — 원소 하나인 표). 묶음 복제는
    // 묶음 표 전체다.
    const PackageAssetRemap selfRewrite[] = {{original, context.asset}};
    DuplicateRemap remap(allocator);
    remap.fresh = context.asset;
    remap.table = &context.table;
    remap.soft = context.group != nullptr ? context.group->Table()
                                          : Span<const PackageAssetRemap>(selfRewrite);
    for (usize slot = 0; slot < references.Size(); ++slot) {
        const ObjectHandle reference = references[slot];
        if (reference.IsNull()) {
            // 미해결 import를 null로 저장한 칸이다. 묶음이 있으면 그 대상이 묶음 prefab(배치
            // 원형)인지 가를 수 없다 — hook은 import id를 보지 못한다(16.39.2절 G4, PA1f3c가
            // 판정을 배치 원형 id로 옮기며 없앤다).
            if (context.group != nullptr) {
                Log::Error(LogLevelDuplicate,
                           "Level {Level} has an empty hard dependency slot {Slot}; a group copy "
                           "cannot tell whether it was a prefab copied in the same group",
                           original.value, static_cast<uint64>(slot));
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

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

        // 묶음 값 그래프 대표(prefab — 배치 원형)를 Hard로 가리키면 배치 Entity·주소·baseRevision을
        // 그 기록으로 바꿔야 한다 — 레벨 배치 기록 잇기(16.39.2절 G9, PA1f3c) 전에는 받지
        // 않는다(집합은 묶음이 있으면 거부하지 않는다 — G4).
        if (context.group == nullptr || context.group->CopyOf(target).IsNull()) {
            continue;
        }

        TypeId type{};
        {
            auto lease = registry.AcquireType(context.access, reference);
            if (!lease) {
                Log::Error(LogLevelDuplicate,
                           "Level {Level} could not read the type of hard dependency {Target}: "
                           "{Error}",
                           original.value, target.value, ErrorCodeName(lease.Error()));
                return Result<void>::Failure(lease.Error());
            }

            type = lease.Value().Id();
        }

        auto graph = context.table.IsValueGraphRepresentative(type);
        if (!graph) {
            Log::Error(LogLevelDuplicate,
                       "Level {Level} could not tell whether hard dependency {Target} is a value "
                       "graph asset: {Error}",
                       original.value, target.value, ErrorCodeName(graph.Error()));
            return Result<void>::Failure(graph.Error());
        }

        if (graph.Value()) {
            Log::Error(
                LogLevelDuplicate,
                "Level {Level} holds asset {Target} as a hard dependency, which is copied in "
                "the same group; group copies of levels that place copied prefabs are not "
                "supported yet",
                original.value, target.value);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    algo::Sort(remap.assets.View(), &DuplicateAssetLess);
    EntityRemapAssets assets;
    assets.registry = &registry;
    assets.access = &context.access;
    assets.find = &FindDuplicateAsset;
    assets.softAsset = &RemapDuplicateSoftAsset;
    assets.user = &remap;

    auto bytes = sink.ReadBulk(body);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    LevelBodyEncodeResult encoded(allocator);
    // 다시 매긴 Entity 대응표다(미해결 경고에서 펼친 노드 파생 값을 같은 Level 값으로 센다).
    Array<EntityRemap> issued(allocator);
    ErrorCode error = ErrorCode::None;
    {
        RegistryOptions options;
        options.names = registry.Names();
        ObjectRegistry temporary(allocator, context.types, NewLevelRegistryContext, options);
        const ObjectAccessContext access = temporary.OwnerAccess();
        {
            WorldBodyLoadOptions load;
            load.configuration = ClassDefaultsConfiguration::Editor;
            load.keepUnresolvedEventBindings = true;
            auto stage = BeginLevelBody(allocator, temporary, context.types, access, bytes.Value(),
                                        WorldBodyTables{types.View(), subobjects.View()}, load);
            if (!stage) {
                error = stage.Error();
            } else if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
                error = valid.Error();
            } else {
                ConstructionContext transaction(temporary, access);
                auto root = CommitLevelBody(*stage.Value(), transaction, {});
                EntityRemapCallbacks callbacks;
                callbacks.issue = &IssueDuplicatedEntity;
                callbacks.issueInstance = &IssueDuplicatedPlacement;
                callbacks.placement = &FindPlacementRemap;
                callbacks.assets = &assets;
                callbacks.user = &remap;
                if (!root) {
                    error = root.Error();
                } else if (auto remapped = RemapEntities(temporary, context.types, access,
                                                         stage.Value()->Nodes(), callbacks, issued);
                           !remapped) {
                    error = remapped.Error();
                } else if (auto made = EncodeLevelBody(
                               allocator, temporary, context.types, access, root.Value().Handle(),
                               LevelSaveConfig::Editor, encoded, WorldBodySoftRewrite{remap.soft});
                           !made) {
                    error = made.Error();
                }
            }
        }

        if (auto closed = temporary.Shutdown(access); !closed && error == ErrorCode::None) {
            error = closed.Error();
        }
    }

    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    // 클래스 배치·기본값이 저장 뒤 바뀌었으면 다시 인코딩한 본문(새 선언 subobject 노드·새 지문)과
    // 원본에서 옮기는 표가 어긋나 사본이 열리지 않는다. 원본을 먼저 다시 저장하게 한다.
    if (!SameTables(encoded.description, types.View(), subobjects.View(), objectCount)) {
        Log::Error(LogLevelDuplicate,
                   "Level {Level} was saved with class layouts or defaults that changed since; "
                   "save it again before duplicating it",
                   original.value);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 사본 Actor도 아니고 entityLevels 행도 없는 값(지워진 같은 Level Actor·대상 레벨을 모르는 다른
    // Level 값)은 옛 값으로 남는다 — 경고(값 수, 4.2절 한계). 다시 매긴 값(펼친 노드 파생 값 —
    // 임시 Registry에는 펼친 Actor가 없어 인코딩이 다른 Level 값으로 낸다)은 같은 Level 값이다.
    Array<Guid> remapped(allocator);
    if (!remapped.TryReserve(issued.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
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

    if (auto replaced = sink.ReplaceBulk(body, Move(encoded.bytes)); !replaced) {
        return replaced;
    }

    if (unresolved == 0) {
        return Result<void>::Success();
    }

    Log::Warning(LogLevelDuplicate,
                 "Duplicate {Copy} of level {Level} keeps {Count} entity references whose target "
                 "is neither in the copy nor in a known level; they may resolve to actors of the "
                 "original level",
                 context.asset.value, original.value, unresolved);
    return sink.Warn(AssetDiagnosticCode::UnresolvedEntityReference, unresolved);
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
    hooks.valueGraphRepresentative = true;
    return table.Register(GeneratedType<LevelAsset>::Id(), hooks);
}

WorldBodyReferenceRules LevelReferenceRules() noexcept {
    static const TypeId representatives[] = {GeneratedType<LevelAsset>::Id()};
    WorldBodyReferenceRules rules;
    rules.softRepresentatives = representatives;
    return rules;
}

Result<ObjectHandle> NewLevelAsset(Allocator& allocator, EditorPackageSet& set, TypeRegistry& types,
                                   const LogicalPath& path, AssetId id,
                                   AssetDiagnostic* failure) noexcept {
    // 빈 Level 하나의 본문(정책 없는 임시 Registry — World 장부 밖).
    LevelBodyEncodeResult encoded(allocator);
    {
        ObjectRegistry temporary(allocator, types, NewLevelRegistryContext);
        const ObjectAccessContext access = temporary.OwnerAccess();
        ErrorCode error = ErrorCode::None;
        {
            auto level = temporary.NewObject<Level>(access, GeneratedType<Level>::Id());
            if (!level) {
                error = level.Error();
            } else if (auto made = EncodeLevelBody(allocator, temporary, types, access,
                                                   level.Value().Handle(), LevelSaveConfig::Editor,
                                                   encoded);
                       !made) {
                error = made.Error();
            }
        }

        if (auto closed = temporary.Shutdown(access); !closed && error == ErrorCode::None) {
            error = closed.Error();
        }

        if (error != ErrorCode::None) {
            return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, error, id);
        }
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

    auto body = set.StageBulk(created, Move(encoded.bytes));
    if (!body) {
        return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, body.Error(), created);
    }

    NewLevelFields fields;
    fields.body = body.Value();
    fields.description = &encoded.description;
    fields.actorCount = encoded.actorCount;
    if (auto written = set.WriteSaveFields(created, &WriteNewLevelFields, &fields); !written) {
        return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, written.Error(), created);
    }

    return package;
}

} // namespace rocks
