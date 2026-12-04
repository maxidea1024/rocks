#include <Base/Compiler.h>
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

    for (const LevelBodyType& row : value.Value()->bodyTypes) {
        char storage[GuidTextBytes];
        FixedStringBuilder text{Span<char>(storage)};
        if (auto formatted = text.TryAppendFormat("{}", row.type); !formatted) {
            return formatted;
        }

        if (auto added = sink.Add(LevelBodyTypeTagKey, text.View()); !added) {
            return added;
        }
    }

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
    const LevelBodyDescription* description = nullptr;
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
bool SameTables(const LevelBodyDescription& description, Span<const LevelBodyType> types,
                Span<const LevelBodySubobject> subobjects, uint32 objectCount) noexcept {
    if (description.objectCount != objectCount || description.types.Size() != types.Size() ||
        description.subobjects.Size() != subobjects.Size()) {
        return false;
    }

    for (usize index = 0; index < types.Size(); ++index) {
        const LevelBodyType& made = description.types[index];
        const LevelBodyType& kept = types[index];
        if (made.type != kept.type || made.schemaVersion != kept.schemaVersion ||
            made.classDefaults != kept.classDefaults) {
            return false;
        }
    }

    for (usize index = 0; index < subobjects.Size(); ++index) {
        const LevelBodySubobject& made = description.subobjects[index];
        const LevelBodySubobject& kept = subobjects[index];
        if (made.owner != kept.owner || made.subobject != kept.subobject ||
            made.defaults != kept.defaults) {
            return false;
        }
    }

    return true;
}

// 복제의 Entity ID 새 값이다(4.2절 — DeriveGuid(DuplicatedEntityDomain, 사본 id, 옛 값), 결정적).
Result<Guid> IssueDuplicatedEntity(void* user, Guid old) noexcept {
    return Result<Guid>::Success(
        DeriveGuid(World::DuplicatedEntityDomain, static_cast<const AssetId*>(user)->value, old));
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
    Array<LevelBodyType> types(allocator);
    Array<LevelBodySubobject> subobjects(allocator);
    Array<Guid> rowEntities(allocator);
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
        if (value.Value()->bodyCodec != LevelBodyCodec::None) {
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
        }
    }

    auto bytes = sink.ReadBulk(body);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    LevelBodyEncodeResult encoded(allocator);
    ErrorCode error = ErrorCode::None;
    {
        RegistryOptions options;
        options.names = registry.Names();
        ObjectRegistry temporary(allocator, context.types, NewLevelRegistryContext, options);
        const ObjectAccessContext access = temporary.OwnerAccess();
        {
            LevelBodyLoadOptions load;
            load.configuration = ClassDefaultsConfiguration::Editor;
            load.keepUnresolvedEventBindings = true;
            auto stage = BeginLevelBody(allocator, temporary, context.types, access, bytes.Value(),
                                        LevelBodyTables{types.View(), subobjects.View()}, load);
            if (!stage) {
                error = stage.Error();
            } else if (auto valid = ValidateLevelBody(*stage.Value()); !valid) {
                error = valid.Error();
            } else {
                ConstructionContext transaction(temporary, access);
                auto root = CommitLevelBody(*stage.Value(), transaction, {});
                AssetId fresh = context.asset;
                EntityRemapCallbacks callbacks;
                callbacks.issue = &IssueDuplicatedEntity;
                callbacks.user = &fresh;
                Array<EntityRemap> issued(allocator);
                if (!root) {
                    error = root.Error();
                } else if (auto remapped = RemapEntities(temporary, context.types, access,
                                                         stage.Value()->Nodes(), callbacks, issued);
                           !remapped) {
                    error = remapped.Error();
                } else if (auto made =
                               EncodeLevelBody(allocator, temporary, context.types, access,
                                               root.Value().Handle(), LevelSaveConfig::Editor,
                                               encoded, LevelBodySoftRewrite{original, fresh});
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
    // Level 값)은 옛 값으로 남는다 — 경고(값 수, 4.2절 한계).
    uint64 unresolved = 0;
    for (const Guid& entity : encoded.crossLevelEntities) {
        if (!level_entity_order::Contains(rowEntities.View(), entity)) {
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

Result<AssetTypeHookRegistration> RegisterLevelAssetHooks(AssetTypeHookTable& table) noexcept {
    AssetTypeHooks hooks;
    hooks.tags = &LevelTags;
    hooks.duplicate = &DuplicateLevel;
    hooks.valueGraphRepresentative = true;
    return table.Register(GeneratedType<LevelAsset>::Id(), hooks);
}

Result<void> ClassifyLevelReferences(Allocator& allocator, const AssetIndex& index,
                                     const AssetTypeHookTable& hooks,
                                     Span<const LevelBodySoftUse> uses,
                                     Array<LevelReferenceRow>& out,
                                     AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(uses.Size()); !reserved) {
        return reserved;
    }

    for (const LevelBodySoftUse& use : uses) {
        LevelReferenceRow row(allocator);
        if (auto copied = row.value.TryAssign(use.value); !copied) {
            return copied;
        }

        row.required = use.required;
        auto entry = index.FindById(use.value.asset);
        if (!entry) {
            if (entry.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(entry.Error());
            }

            if (use.required) {
                return Fail<void>(failure, AssetDiagnosticCode::MissingDependency,
                                  ErrorCode::NotFound, AssetId{}, use.value.asset);
            }

            row.issue = LevelReferenceIssue::Missing;
            (void)out.TryPushBack(Move(row));
            continue;
        }

        auto valueGraph = hooks.IsValueGraphRepresentative(entry.Value()->type);
        if (!valueGraph && valueGraph.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(valueGraph.Error());
        }

        const bool level = valueGraph && valueGraph.Value();
        if (level) {
            row.kind = use.plain || use.lazy ? LevelReferenceKind::Soft : LevelReferenceKind::None;
        } else if (use.plain) {
            row.kind = LevelReferenceKind::Hard;
        } else if (use.lazy) {
            row.kind = LevelReferenceKind::Soft;
        } else {
            row.kind = LevelReferenceKind::EditorOnly;
        }

        (void)out.TryPushBack(Move(row));
    }

    return Result<void>::Success();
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
