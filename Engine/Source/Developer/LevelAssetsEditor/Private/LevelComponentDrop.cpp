#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <WorldBody/WorldBodyRegistryBinding.h>
#include "LevelComponentRows.h"

// componentData 행 대조·버리기다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.3절 열기 5 —
// 형이 바뀐 행의 복구, 명령 level-data-drop).
namespace rocks {

namespace {

constexpr LogCategory LogLevelComponentDrop{"LevelAssets"};

// 대조용 임시 Registry의 문맥 값이다("LEVLDATA").
constexpr ContextId LevelComponentCheckContext{0x4c45564c44415441ull, 1};

template <class T>
Result<T> LevelComponentDropFail(AssetDiagnostic* failure, AssetDiagnosticCode code,
                                 ErrorCode error, AssetId asset) noexcept {
    if (failure != nullptr && failure->code == AssetDiagnosticCode::None) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
    }

    return Result<T>::Failure(error);
}

// asset 패키지의 대표 LevelAsset handle이다(열려 있지 않으면 연다).
Result<ObjectHandle> OpenLevelComponentAsset(EditorPackageSet& set, AssetId asset,
                                             AssetDiagnostic* failure) noexcept {
    Result<ObjectHandle> package = Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    if (const EditorPackageInfo* info = set.Find(asset)) {
        package = Result<ObjectHandle>::Success(info->package);
    } else {
        package = set.Open(asset, nullptr, failure);
    }

    if (!package) {
        return package;
    }

    auto representative = set.Registry().FindChild(set.Access(), package.Value(), StringView());
    if (!representative) {
        return LevelComponentDropFail<ObjectHandle>(failure, AssetDiagnosticCode::None,
                                                    representative.Error(), asset);
    }

    return representative;
}

bool LevelComponentKeyLess(const EntityRef& left, const EntityRef& right) noexcept {
    return CompareLevelComponentKey(left.entity, left.subPath.View(), right.entity,
                                    right.subPath.View()) < 0;
}

// 버리기 쓰기 입력이다(WriteSaveFields user).
struct LevelComponentDropRequest {
    AssetId asset;
    Span<const EntityRef> keys;
    uint32 dropped = 0;
};

// keys(키 순)의 행을 뺀 표로 바꾼다. 없는 키가 있으면 아무것도 바꾸지 않고 NotFound다.
Result<void> WriteLevelComponentDrop(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle asset, void* user) noexcept {
    LevelComponentDropRequest& request = *static_cast<LevelComponentDropRequest*>(user);
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    LevelAsset& level = *pointer.Value();
    for (const EntityRef& key : request.keys) {
        if (FindLevelComponentData(level.componentData.View(), key.entity, key.subPath.View()) ==
            nullptr) {
            Log::Error(LogLevelComponentDrop,
                       "Level {Level} has no component data row at entity {Entity} path '{Path}' "
                       "to drop",
                       request.asset.value, key.entity, key.subPath.View());
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    Array<LevelComponentData> kept(level.componentData.GetAllocator());
    if (auto reserved = kept.TryReserve(level.componentData.Size()); !reserved) {
        return reserved;
    }

    usize next = 0;
    for (LevelComponentData& row : level.componentData) {
        while (next < request.keys.Size() &&
               CompareLevelComponentKey(request.keys[next].entity,
                                        request.keys[next].subPath.View(), row.entity,
                                        row.subPath.View()) < 0) {
            ++next;
        }

        if (next < request.keys.Size() &&
            CompareLevelComponentKey(request.keys[next].entity, request.keys[next].subPath.View(),
                                     row.entity, row.subPath.View()) == 0) {
            Log::Warning(LogLevelComponentDrop,
                         "Level {Level} component data row at entity {Entity} path '{Path}' "
                         "(type {Type}, {Bytes} bytes) is dropped",
                         request.asset.value, row.entity, row.subPath.View(), row.type,
                         row.data.rawBytes);
            ++request.dropped;
            continue;
        }

        (void)kept.TryPushBack(Move(row));
    }

    level.componentData = Move(kept);
    return Result<void>::Success();
}

// 저장에 실패한 버리기의 행 표를 되돌린다(WriteSaveFields user — 버리기 전 행의 사본을 옮겨 넣는다,
// 할당 없음).
Result<void> RestoreLevelComponentRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle asset, void* user) noexcept {
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    pointer.Value()->componentData = Move(*static_cast<Array<LevelComponentData>*>(user));
    return Result<void>::Success();
}

} // namespace

Result<void> FindMismatchedLevelComponentData(Allocator& allocator, EditorPackageSet& set,
                                              AssetId asset, Array<EntityRef>& out,
                                              uint32& unchecked,
                                              AssetDiagnostic* failure) noexcept {
    out.Clear();
    unchecked = 0;
    auto representative = OpenLevelComponentAsset(set, asset, failure);
    if (!representative) {
        return Result<void>::Failure(representative.Error());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    BulkDataRef body{};
    WorldBodyCodec codec = WorldBodyCodec::None;
    uint64 rawBytes = 0;
    Array<WorldBodyType> types(allocator);
    Array<WorldBodySubobject> subobjects(allocator);
    Array<LevelComponentData> rows(allocator);
    {
        auto borrowed = registry.Resolve<LevelAsset>(access, representative.Value());
        if (!borrowed) {
            return LevelComponentDropFail<void>(failure,
                                                borrowed.Error() == ErrorCode::TypeMismatch
                                                    ? AssetDiagnosticCode::TypeMismatch
                                                    : AssetDiagnosticCode::None,
                                                borrowed.Error(), asset);
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return LevelComponentDropFail<void>(failure, AssetDiagnosticCode::None, pointer.Error(),
                                                asset);
        }

        body = pointer.Value()->body;
        codec = pointer.Value()->bodyCodec;
        rawBytes = pointer.Value()->bodyRawBytes;
        if (!types.TryAppend(pointer.Value()->bodyTypes.View()) ||
            !subobjects.TryAppend(pointer.Value()->bodySubobjects.View())) {
            return LevelComponentDropFail<void>(failure, AssetDiagnosticCode::None,
                                                ErrorCode::OutOfMemory, asset);
        }

        if (auto copied =
                level_detail::CopyLevelComponentRows(pointer.Value()->componentData.View(), rows);
            !copied) {
            return LevelComponentDropFail<void>(failure, AssetDiagnosticCode::None, copied.Error(),
                                                asset);
        }
    }

    if (auto checked = CheckLevelComponentDataTable(rows.View(), asset); !checked) {
        return LevelComponentDropFail<void>(failure, AssetDiagnosticCode::CorruptPackage,
                                            checked.Error(), asset);
    }

    if (rows.IsEmpty()) {
        return Result<void>::Success();
    }

    const EditorPackageInfo* info = set.Find(asset);
    if (info == nullptr || info->store == nullptr) {
        return LevelComponentDropFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::NotFound,
                                            asset);
    }

    auto stored = info->store->ReadBulk(body);
    if (!stored) {
        return LevelComponentDropFail<void>(failure, AssetDiagnosticCode::CorruptPackage,
                                            stored.Error(), asset);
    }

    Array<uint8> scratch(allocator);
    auto bytes = DecodeWorldBodyBytes(codec, rawBytes, MaxLevelBodyBytes, stored.Value(), scratch);
    if (!bytes) {
        return LevelComponentDropFail<void>(failure, AssetDiagnosticCode::CorruptPackage,
                                            bytes.Error(), asset);
    }

    Array<level_detail::LevelComponentPending> pending(allocator);
    if (auto read = level_detail::ReadLevelComponentRows(*info->store, rows.View(), pending);
        !read) {
        return LevelComponentDropFail<void>(failure, AssetDiagnosticCode::None, read.Error(),
                                            asset);
    }

    // 열기와 같은 해석(Editor 구성·미해결 이벤트 바인딩 보존·모르는 타입 건너뛰기)을 정책 없는 임시
    // Registry에 한다(World·장부 없음).
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    ErrorCode error = ErrorCode::None;
    Array<usize> failedRows(allocator);
    uint32 skipped = 0;
    RegistryOptions options;
    options.names = registry.Names();
    ObjectRegistry temporary(allocator, registry.Types(), LevelComponentCheckContext, options);
    const ObjectAccessContext checkAccess = temporary.OwnerAccess();
    // Sparks 클래스 객체를 만들 수 있게 runtime을 묶는다(03-SaveLoad.ko.md 3.7절 LP8a).
    WorldBodyRegistryBinding binding("Level", asset.value, "component data check");
    if (auto bindResult = binding.Bind(temporary); !bindResult) {
        error = bindResult.Error();
    }

    if (error == ErrorCode::None) {
        WorldBodyLoadOptions load;
        load.configuration = ClassDefaultsConfiguration::Editor;
        load.keepUnresolvedEventBindings = true;
        load.skipUnknownTypes = true;
        load.diagnostic = &code;
        auto stage =
            BeginLevelBody(allocator, temporary, registry.Types(), checkAccess, bytes.Value(),
                           WorldBodyTables{types.View(), subobjects.View()}, load);
        if (!stage) {
            error = stage.Error();
        } else if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            error = valid.Error();
        } else {
            ConstructionContext transaction(temporary, checkAccess);
            auto root = CommitLevelBody(*stage.Value(), transaction, {});
            level_detail::LevelComponentMatch match;
            level_detail::LevelVanishedRows vanished(allocator);
            if (!root) {
                error = root.Error();
            } else if (auto collected = vanished.Collect(*stage.Value(), temporary, checkAccess);
                       !collected) {
                error = collected.Error();
            } else if (auto matched = level_detail::MatchLevelComponentRows(
                           allocator, temporary, checkAccess, root.Value().Handle(), asset,
                           pending.View(), stage.Value()->SkippedNodes(), vanished, match,
                           &failedRows);
                       !matched) {
                error = matched.Error();
            } else {
                skipped = match.skipped;
            }
        }
    }

    auto closed = temporary.Shutdown(checkAccess);
    if (!closed && error == ErrorCode::None) {
        error = closed.Error();
    }

    binding.Release(closed.IsOk());

    if (error != ErrorCode::None) {
        Log::Error(LogLevelComponentDrop,
                   "Level {Level} component data could not be checked against its body: {Error}",
                   asset.value, ErrorCodeName(error));
        return LevelComponentDropFail<void>(failure, code, error, asset);
    }

    if (auto reserved = out.TryReserve(failedRows.Size()); !reserved) {
        return reserved;
    }

    unchecked = skipped;

    for (const usize index : failedRows) {
        EntityRef key(out.GetAllocator());
        key.entity = pending[index].key.entity;
        if (auto assigned = key.subPath.TryAssign(pending[index].key.subPath.View()); !assigned) {
            return assigned;
        }

        (void)out.TryPushBack(Move(key));
    }

    return Result<void>::Success();
}

Result<uint32> DropLevelComponentData(Allocator& allocator, EditorPackageSet& set,
                                      const AssetDatabaseLock& lock, AssetId asset,
                                      Span<const EntityRef> keys,
                                      AssetDiagnostic* failure) noexcept {
    using Out = uint32;
    if (keys.IsEmpty() || asset.IsNull()) {
        return LevelComponentDropFail<Out>(failure, AssetDiagnosticCode::None,
                                           ErrorCode::InvalidArgument, asset);
    }

    Array<EntityRef> sorted(allocator);
    if (auto reserved = sorted.TryReserve(keys.Size()); !reserved) {
        return LevelComponentDropFail<Out>(failure, AssetDiagnosticCode::None, reserved.Error(),
                                           asset);
    }

    for (const EntityRef& key : keys) {
        EntityRef copy(allocator);
        copy.entity = key.entity;
        if (auto assigned = copy.subPath.TryAssign(key.subPath.View()); !assigned) {
            return LevelComponentDropFail<Out>(failure, AssetDiagnosticCode::None, assigned.Error(),
                                               asset);
        }

        (void)sorted.TryPushBack(Move(copy));
    }

    algo::Sort(sorted.View(), &LevelComponentKeyLess);
    for (usize index = 1; index < sorted.Size(); ++index) {
        if (!LevelComponentKeyLess(sorted[index - 1], sorted[index])) {
            Log::Error(LogLevelComponentDrop,
                       "Level {Level} component data drop names entity {Entity} path '{Path}' "
                       "twice",
                       asset.value, sorted[index].entity, sorted[index].subPath.View());
            return LevelComponentDropFail<Out>(failure, AssetDiagnosticCode::None,
                                               ErrorCode::InvalidArgument, asset);
        }
    }

    auto representative = OpenLevelComponentAsset(set, asset, failure);
    if (!representative) {
        return Result<Out>::Failure(representative.Error());
    }

    if (const EditorPackageInfo* info = set.Find(asset); info != nullptr && info->readOnly) {
        return LevelComponentDropFail<Out>(failure, AssetDiagnosticCode::NewerVersion,
                                           ErrorCode::Unsupported, asset);
    }

    // 저장이 실패하면 되돌릴 버리기 전 행과 dirty다.
    Array<LevelComponentData> previous(allocator);
    const bool wasDirty = set.Find(asset)->dirty;
    {
        auto borrowed = set.Registry().Resolve<LevelAsset>(set.Access(), representative.Value());
        if (!borrowed) {
            return LevelComponentDropFail<Out>(failure,
                                               borrowed.Error() == ErrorCode::TypeMismatch
                                                   ? AssetDiagnosticCode::TypeMismatch
                                                   : AssetDiagnosticCode::None,
                                               borrowed.Error(), asset);
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return LevelComponentDropFail<Out>(failure, AssetDiagnosticCode::None, pointer.Error(),
                                               asset);
        }

        if (auto copied = level_detail::CopyLevelComponentRows(
                pointer.Value()->componentData.View(), previous);
            !copied) {
            return LevelComponentDropFail<Out>(failure, AssetDiagnosticCode::None, copied.Error(),
                                               asset);
        }
    }

    LevelComponentDropRequest request{asset, sorted.View()};
    if (auto written = set.WriteSaveFields(asset, &WriteLevelComponentDrop, &request); !written) {
        return LevelComponentDropFail<Out>(failure, AssetDiagnosticCode::None, written.Error(),
                                           asset);
    }

    if (auto saved = set.Save(asset, lock, EditorSaveOptions{}, nullptr, failure); !saved) {
        // 저장하지 못한 버리기는 메모리 행도 되돌린다(같은 집합에서 다시 열 때 버린 행의 노드가
        // "행 없음"으로 보여 다음 저장이 데이터를 조용히 지우지 않게).
        auto restored = set.WriteSaveFields(asset, &RestoreLevelComponentRows, &previous);
        if (restored) {
            restored = set.SetDirty(asset, wasDirty);
        }

        if (!restored) {
            Log::Error(LogLevelComponentDrop,
                       "Level {Level} component data rows could not be restored after the drop "
                       "was not saved ({Error}); reopen the level before saving it",
                       asset.value, ErrorCodeName(restored.Error()));
        } else {
            Log::Warning(LogLevelComponentDrop,
                         "Level {Level} could not be saved after dropping component data rows "
                         "({Error}); the rows are kept",
                         asset.value, ErrorCodeName(saved.Error()));
        }

        return Result<Out>::Failure(saved.Error());
    }

    return Result<Out>::Success(request.dropped);
}

} // namespace rocks
