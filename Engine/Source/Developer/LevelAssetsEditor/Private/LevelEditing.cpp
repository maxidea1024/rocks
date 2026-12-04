#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/Level.generated.h>

// 편집기 레벨 저장·열기다(Docs/Design/LevelPackage 3.2절 LP3).
namespace rocks {

namespace {

constexpr LogCategory LogLevelEditing{"LevelAssets"};

template <class T>
Result<T> LevelEditFail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                        AssetId asset, AssetId related = {}) noexcept {
    if (failure != nullptr && failure->code == AssetDiagnosticCode::None) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
        failure->related = related;
    }

    return Result<T>::Failure(error);
}

// id 패키지의 Package handle이다(열려 있지 않으면 연다).
Result<ObjectHandle> OpenPackage(EditorPackageSet& set, AssetId id,
                                 AssetDiagnostic* failure) noexcept {
    if (const EditorPackageInfo* info = set.Find(id)) {
        return Result<ObjectHandle>::Success(info->package);
    }

    return set.Open(id, nullptr, failure);
}

// 저장 단계가 LevelAsset에 쓰는 값이다(WriteSaveFields 입력).
struct LevelSaveFields {
    BulkDataRef body{};
    const LevelBodyEncodeResult* encoded = nullptr;
    Span<const ObjectHandle> hard;
    Span<const ObjectHandle> editorOnly;
    Span<const SoftObjectRef<>> soft;
    Span<const LevelEntityLevel> entities;
};

Result<void> ReplaceLevelReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle asset, ObjectRefArray<Object>& array,
                                    Span<const ObjectHandle> targets) noexcept {
    if (auto cleared = registry.ClearReferences(access, asset, array); !cleared) {
        return cleared;
    }

    for (const ObjectHandle target : targets) {
        if (auto added = registry.AddReference(access, asset, array, target); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> WriteLevelSaveFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle asset, void* user) noexcept {
    const LevelSaveFields& fields = *static_cast<const LevelSaveFields*>(user);
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    LevelAsset& level = *pointer.Value();
    // 값 필드는 사본을 먼저 만들고(할당 실패면 아무것도 바꾸지 않는다) 이동으로 넣는다.
    Array<LevelBodyType> types(level.bodyTypes.GetAllocator());
    Array<LevelBodySubobject> subobjects(level.bodySubobjects.GetAllocator());
    Array<SoftObjectRef<>> soft(level.softReferences.GetAllocator());
    Array<LevelEntityLevel> entities(level.entityLevels.GetAllocator());
    if (!types.TryAppend(fields.encoded->description.types.View()) ||
        !subobjects.TryAppend(fields.encoded->description.subobjects.View()) ||
        !soft.TryReserve(fields.soft.Size()) || !entities.TryReserve(fields.entities.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const SoftObjectRef<>& value : fields.soft) {
        SoftObjectRef<> copy(soft.GetAllocator());
        if (auto assigned = copy.TryAssign(value); !assigned) {
            return assigned;
        }

        (void)soft.TryPushBack(Move(copy));
    }

    for (const LevelEntityLevel& row : fields.entities) {
        LevelEntityLevel copy(entities.GetAllocator());
        copy.entity = row.entity;
        if (auto assigned = copy.level.TryAssign(row.level); !assigned) {
            return assigned;
        }

        (void)entities.TryPushBack(Move(copy));
    }

    // 참조 배열은 옛 원소를 받아 두고 바꾼다 — 실패하면 옛 원소로 되돌린다(값 필드는 아직 그대로라
    // 객체가 옛 본문과 새 의존 표를 함께 갖지 않게 — EditorPackageSet WriteSaveFields 계약).
    Array<ObjectHandle> oldHard(types.GetAllocator());
    for (usize index = 0; index < level.assetReferences.Size(); ++index) {
        if (auto pushed = oldHard.TryPushBack(level.assetReferences[index]); !pushed) {
            return pushed;
        }
    }

    auto restoreHard = [&]() noexcept {
        if (!ReplaceLevelReferences(registry, access, asset, level.assetReferences,
                                    oldHard.View())) {
            Log::Error(LogLevelEditing,
                       "Level save could not restore the asset references after a failed write; "
                       "the open level package must be reopened before it is saved");
        }
    };
    if (auto replaced =
            ReplaceLevelReferences(registry, access, asset, level.assetReferences, fields.hard);
        !replaced) {
        restoreHard();
        return replaced;
    }

#if ROCKS_WITH_EDITOR_DATA
    Array<ObjectHandle> oldEditorOnly(types.GetAllocator());
    for (usize index = 0; index < level.editorAssetReferences.Size(); ++index) {
        if (auto pushed = oldEditorOnly.TryPushBack(level.editorAssetReferences[index]); !pushed) {
            restoreHard();
            return pushed;
        }
    }

    if (auto replaced = ReplaceLevelReferences(registry, access, asset, level.editorAssetReferences,
                                               fields.editorOnly);
        !replaced) {
        if (!ReplaceLevelReferences(registry, access, asset, level.editorAssetReferences,
                                    oldEditorOnly.View())) {
            Log::Error(LogLevelEditing,
                       "Level save could not restore the editor-only asset references after a "
                       "failed write; the open level package must be reopened before it is saved");
        }

        restoreHard();
        return replaced;
    }
#endif

    level.body = fields.body;
    level.bodyCodec = LevelBodyCodec::None;
    level.bodyRawBytes = 0;
    level.bodyTypes = Move(types);
    level.bodySubobjects = Move(subobjects);
    level.softReferences = Move(soft);
    level.entityLevels = Move(entities);
    level.objectCount = fields.encoded->description.objectCount;
    level.actorCount = fields.encoded->actorCount;
    return Result<void>::Success();
}

// 열기 해석에 주는 hook이다(새 스키마 읽기 전용 해석에 hook이 있어야 한다 — 진단은 버린다).
class LevelOpenHooks final : public FieldCodecHooks {};

} // namespace

Result<LevelSaveResult> SaveLevel(Allocator& allocator, EditorPackageSet& set,
                                  AssetDatabaseLock& lock, World& world, ObjectHandle level,
                                  AssetId asset, AssetDiagnostic* failure) noexcept {
    using Out = LevelSaveResult;
    if (set.Index() == nullptr || set.Hooks() == nullptr || asset.IsNull()) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                  asset);
    }

    auto package = OpenPackage(set, asset, failure);
    if (!package) {
        return Result<Out>::Failure(package.Error());
    }

    // 읽기 전용 패키지는 메모리를 바꾸기 전에 거부한다(건너뛰고 연 레벨의 손실 본문이 객체에
    // 들어가지 않게 — Save와 같은 진단).
    if (const EditorPackageInfo* info = set.Find(asset); info != nullptr && info->readOnly) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::NewerVersion,
                                  ErrorCode::Unsupported, asset);
    }

    // 다른 레벨 패키지로 편입한 Level을 이 패키지에 덮어쓰지 않는다(패키지 없는 Level은 된다 — 새
    // 레벨·다른 이름으로 저장).
    auto owner = world.GetLevelAsset(level);
    if (!owner) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, owner.Error(), asset);
    }

    if (!owner.Value().IsNull() && owner.Value() != asset) {
        Log::Error(LogLevelEditing,
                   "Level from package {Owner} cannot be saved into level package {Level}",
                   owner.Value().value, asset.value);
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                  asset, owner.Value());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package.Value(), StringView());
    if (!representative) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, representative.Error(),
                                  asset);
    }

    // 이전 entityLevels(대상이 상주하지 않는 값은 이전 행을 이어 쓴다 — 4.4절).
    Array<LevelEntityLevel> previous(allocator);
    {
        auto borrowed = registry.Resolve<LevelAsset>(access, representative.Value());
        if (!borrowed) {
            return LevelEditFail<Out>(failure,
                                      borrowed.Error() == ErrorCode::TypeMismatch
                                          ? AssetDiagnosticCode::TypeMismatch
                                          : AssetDiagnosticCode::None,
                                      borrowed.Error(), asset);
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, pointer.Error(), asset);
        }

        for (const LevelEntityLevel& row : pointer.Value()->entityLevels) {
            LevelEntityLevel copy(allocator);
            copy.entity = row.entity;
            if (!copy.level.TryAssign(row.level) || !previous.TryPushBack(Move(copy))) {
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None,
                                          ErrorCode::OutOfMemory, asset);
            }
        }
    }

    // 1. 안전 지점(06-World 6.3절): 미룬 일이 남았으면 저장하지 않는다(정리 전이면 파괴 대기
    // Actor가 함께 저장된다). 저장은 World를 바꾸지 않으므로 편집기가 SettleForSave 뒤 다시 부른다.
    if (!world.IsSaveSettled()) {
        Log::Warning(LogLevelEditing,
                     "Level {Level} cannot be saved while the world has pending edits or "
                     "destroys; settle the world and save again",
                     asset.value);
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::Busy, asset);
    }

    // 2. 레벨 저장 검증(6.4절 — 쿠킹이 막힐 것을 저장 때 먼저 알린다).
    {
        Array<LevelDiagnostic> found(allocator);
        auto checked =
            ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(), level,
                                 LevelCheckPoint::EditorSave, found);
        if (!checked) {
            if (checked.Error() != ErrorCode::InvalidArgument || found.IsEmpty()) {
                Log::Error(LogLevelEditing, "Level {Level} save check failed: {Error}", asset.value,
                           ErrorCodeName(checked.Error()));
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, checked.Error(),
                                          asset);
            }

            LogLevelDiagnostics(asset, LevelCheckPoint::EditorSave, found.View());
            auto failed = LevelEditFail<Out>(failure, LevelDiagnosticAssetCode(found[0].code),
                                             ErrorCode::InvalidArgument, asset);
            if (failure != nullptr) {
                failure->detail = found.Size();
            }

            return failed;
        }
    }

    // 3·4. 본문(Editor 구성).
    LevelBodyEncodeResult encoded(allocator);
    if (auto made = EncodeLevelBody(allocator, world.Objects(), world.Objects().Types(),
                                    world.Access(), level, LevelSaveConfig::Editor, encoded);
        !made) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, made.Error(), asset);
    }

    // 5. 의존 표(2.4절).
    Array<LevelReferenceRow> rows(allocator);
    if (auto classified = ClassifyLevelReferences(allocator, *set.Index(), *set.Hooks(),
                                                  encoded.softUses.View(), rows, failure);
        !classified) {
        return Result<Out>::Failure(classified.Error());
    }

    LevelSaveResult result;
    Array<ObjectHandle> hard(allocator);
    Array<ObjectHandle> editorOnly(allocator);
    Array<SoftObjectRef<>> soft(allocator);
    for (const LevelReferenceRow& row : rows) {
        if (row.issue == LevelReferenceIssue::Missing) {
            ++result.missingReferences;
            Log::Warning(LogLevelEditing,
                         "Level {Level} references asset {Target} that is not in the asset index; "
                         "it is left out of the level dependencies",
                         asset.value, row.value.asset.value);
            continue;
        }

        if (row.kind == LevelReferenceKind::Soft) {
            SoftObjectRef<> value(allocator);
            if (!value.TryAssign(row.value) || !soft.TryPushBack(Move(value))) {
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None,
                                          ErrorCode::OutOfMemory, asset);
            }

            continue;
        }

        if (row.kind != LevelReferenceKind::Hard && row.kind != LevelReferenceKind::EditorOnly) {
            continue;
        }

        // Hard·EditorOnly 대상은 패키지 집합에서 연 객체다(읽혀 있지 않으면 읽는다 — import).
        auto target = OpenPackage(set, row.value.asset, failure);
        if (!target) {
            return Result<Out>::Failure(target.Error());
        }

        auto object =
            row.value.objectPath.ByteCount() == 0
                ? registry.FindChild(access, target.Value(), StringView())
                : registry.FindObject(access, target.Value(), row.value.objectPath.View());
        if (!object) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::MissingDependency,
                                      object.Error(), asset, row.value.asset);
        }

        Array<ObjectHandle>& list = row.kind == LevelReferenceKind::Hard ? hard : editorOnly;
        if (!list.TryPushBack(object.Value())) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }
    }

    // entityLevels(4.4절): 다른 Level 값마다 그 Actor가 속한 Level의 레벨 패키지, 상주하지 않으면
    // 이전 행, 둘 다 없으면 경고.
    Array<LevelEntityLevel> entities(allocator);
    for (const Guid& entity : encoded.crossLevelEntities) {
        AssetId owner{};
        const ObjectHandle actor = world.FindActorByEntityId(entity);
        if (!actor.IsNull()) {
            auto actorLevel = world.GetActorLevel(actor);
            auto levelAsset = actorLevel ? world.GetLevelAsset(actorLevel.Value())
                                         : Result<AssetId>::Failure(actorLevel.Error());
            if (levelAsset) {
                owner = levelAsset.Value();
            }
        }

        LevelEntityLevel row(allocator);
        row.entity = entity;
        if (!owner.IsNull()) {
            if (!row.level.TryAssign(owner, StringView())) {
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None,
                                          ErrorCode::OutOfMemory, asset);
            }
        } else {
            // 이전 표도 entity 정렬이다(4.4절 — 저장이 crossLevelEntities 순으로 쓴다).
            usize low = 0;
            usize high = previous.Size();
            while (low < high) {
                const usize middle = low + (high - low) / 2;
                const Guid& seen = previous[middle].entity;
                if (seen.high != entity.high ? seen.high < entity.high : seen.low < entity.low) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }

            const bool found = low < previous.Size() && previous[low].entity == entity &&
                               row.level.TryAssign(previous[low].level).IsOk();

            if (!found) {
                ++result.unresolvedEntityLevels;
                Log::Warning(LogLevelEditing,
                             "Level {Level} has a reference to entity {Entity} in another level "
                             "that is not loaded and has no saved level; it resolves only when "
                             "that level is loaded",
                             asset.value, entity);
                continue;
            }
        }

        if (!entities.TryPushBack(Move(row))) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }
    }

    // 행 검증(4.4절): 대상 레벨의 대표 타입이 LevelAsset이어야 한다(색인 판정 — 아직 색인에 없는 새
    // 레벨은 다음 저장에서 본다).
    for (const LevelEntityLevel& row : entities) {
        auto indexed = set.Index()->FindById(row.level.asset);
        if (!indexed) {
            if (indexed.Error() != ErrorCode::NotFound) {
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, indexed.Error(),
                                          asset);
            }

            continue;
        }

        if (indexed.Value()->type != GeneratedType<LevelAsset>::Id()) {
            Log::Error(LogLevelEditing,
                       "Level {Level} maps entity {Entity} to asset {Target} that is not a level",
                       asset.value, row.entity, row.level.asset.value);
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::TypeMismatch,
                                      ErrorCode::TypeMismatch, asset, row.level.asset);
        }
    }

    // 6. LevelAsset에 쓰고 7. 저장한다.
    result.objects = encoded.description.objectCount;
    result.actors = encoded.actorCount;
    auto body = set.StageBulk(asset, Move(encoded.bytes));
    if (!body) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, body.Error(), asset);
    }

    LevelSaveFields fields{body.Value(),      &encoded,    hard.View(),
                           editorOnly.View(), soft.View(), entities.View()};
    if (auto written = set.WriteSaveFields(asset, &WriteLevelSaveFields, &fields); !written) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, written.Error(), asset);
    }

    if (auto saved = set.Save(asset, lock, EditorSaveOptions{}, nullptr, failure); !saved) {
        return Result<Out>::Failure(saved.Error());
    }

    return Result<Out>::Success(result);
}

Result<LevelOpenResult> OpenLevel(Allocator& allocator, EditorPackageSet& set, World& world,
                                  AssetId asset, AssetDiagnostic* failure) noexcept {
    using Out = LevelOpenResult;
    auto package = OpenPackage(set, asset, failure);
    if (!package) {
        return Result<Out>::Failure(package.Error());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package.Value(), StringView());
    if (!representative) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, representative.Error(),
                                  asset);
    }

    BulkDataRef body{};
    LevelBodyCodec codec = LevelBodyCodec::None;
    uint64 rawBytes = 0;
    Array<LevelBodyType> types(allocator);
    Array<LevelBodySubobject> subobjects(allocator);
    {
        auto borrowed = registry.Resolve<LevelAsset>(access, representative.Value());
        if (!borrowed) {
            return LevelEditFail<Out>(failure,
                                      borrowed.Error() == ErrorCode::TypeMismatch
                                          ? AssetDiagnosticCode::TypeMismatch
                                          : AssetDiagnosticCode::None,
                                      borrowed.Error(), asset);
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, pointer.Error(), asset);
        }

        body = pointer.Value()->body;
        codec = pointer.Value()->bodyCodec;
        rawBytes = pointer.Value()->bodyRawBytes;
        if (!types.TryAppend(pointer.Value()->bodyTypes.View()) ||
            !subobjects.TryAppend(pointer.Value()->bodySubobjects.View())) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }
    }

    const EditorPackageInfo* info = set.Find(asset);
    if (info == nullptr || info->store == nullptr) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::NotFound, asset);
    }

    auto stored = info->store->ReadBulk(body);
    if (!stored) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::CorruptPackage, stored.Error(),
                                  asset);
    }

    Array<uint8> scratch(allocator);
    auto bytes = DecodeLevelBodyBytes(codec, rawBytes, stored.Value(), scratch);
    if (!bytes) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::CorruptPackage, bytes.Error(),
                                  asset);
    }

    // 해석(Editor 구성 — 미해결 이벤트 바인딩 보존, 모르는 타입 건너뛰기 — 2.5절 LP9).
    LevelOpenHooks hooks;
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    LevelBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    options.keepUnresolvedEventBindings = true;
    options.hooks = &hooks;
    options.skipUnknownTypes = true;
    options.diagnostic = &code;
    auto stage =
        BeginLevelBody(allocator, world.Objects(), world.Objects().Types(), world.Access(),
                       bytes.Value(), LevelBodyTables{types.View(), subobjects.View()}, options);
    if (!stage) {
        return LevelEditFail<Out>(failure, code, stage.Error(), asset);
    }

    if (auto valid = ValidateLevelBody(*stage.Value()); !valid) {
        return LevelEditFail<Out>(failure, code, valid.Error(), asset);
    }

    LevelAdoptOptions adopt;
    adopt.levelAsset = asset;
    auto adopted = AdoptLevelBody(allocator, world, *stage.Value(), Move(adopt));
    if (!adopted) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, adopted.Error(), asset);
    }

    LevelOpenResult result;
    result.level = adopted.Value().level;
    result.actors = adopted.Value().actors;
    result.skippedObjects = stage.Value()->SkippedNodes();
    result.droppedEntries = adopted.Value().droppedEntries;
    result.failedActors = adopted.Value().failedActors;
    // 열린 내용이 파일과 같지 않으면 읽기 전용이다(6.6절 LP-W9 — 저장이 그것을 조용히 지우지 않게).
    result.readOnly = stage.Value()->ReadOnly() || result.skippedObjects != 0 ||
                      result.droppedEntries != 0 || result.failedActors != 0;
    if (result.readOnly) {
        Log::Warning(LogLevelEditing,
                     "Level {Level} opened read-only ({Skipped} objects skipped, {Dropped} entries "
                     "dropped, {Failed} actors failed); saving would lose data",
                     asset.value, result.skippedObjects, result.droppedEntries,
                     result.failedActors);
        if (auto marked = set.MarkReadOnly(asset); !marked) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, marked.Error(), asset);
        }
    }

    return Result<Out>::Success(result);
}

} // namespace rocks
