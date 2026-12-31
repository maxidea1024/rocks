#include "PrefabApplyFinish.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabAsset.generated.h>
#include <PrefabEditor/PrefabEditing.h>
#include <World/World.h>

// Apply 저장 공용 부품이다(Docs/Design/Prefab/21-Pf7dMakeVariant.ko.md 16.30.4절).
namespace rocks::prefab_editor_detail {

namespace {

constexpr LogCategory LogPrefabApplySave{"Prefab"};

// actor를 파괴 요청한다(이미 파괴 대기면 건너뜀). 실패는 Error 로그이고 첫 오류를 error에 둔다.
void SaveDestroyActor(World& world, ObjectHandle actor, AssetId asset, ErrorCode& error) noexcept {
    if (actor.IsNull() || world.IsPendingDestroy(actor)) {
        return;
    }

    if (auto destroyed = world.DestroyActor(actor); !destroyed) {
        Log::Error(LogPrefabApplySave,
                   "Prefab {Prefab} apply could not destroy an actor of its scratch editing "
                   "session: {Error}",
                   asset.value, ErrorCodeName(destroyed.Error()));
        if (error == ErrorCode::None) {
            error = destroyed.Error();
        }
    }
}

// 추적 인스턴스 id의 Actor를 모두 파괴 요청한다(없는 id는 건너뜀).
void SaveDestroyInstance(PrefabWorld& prefabs, PrefabInstanceId id, AssetId asset,
                         ErrorCode& error) noexcept {
    const PrefabInstanceRecord* record = id.IsValid() ? prefabs.FindInstance(id) : nullptr;
    if (record == nullptr) {
        return;
    }

    for (const ObjectHandle actor : record->actors) {
        SaveDestroyActor(prefabs.GetWorld(), actor, asset, error);
    }
}

// 적용 세션을 닫는다(16.29.12절 8): 세션 Actor와 중첩·variant 추적 항목 Actor를 파괴 요청하고
// Settle한 뒤 세션을 비운다. 파괴·Settle 실패는 Error 로그이고 첫 오류를 돌려준다(세션은 늘
// 비운다).
Result<void> SaveCloseSession(PrefabWorld& prefabs, PrefabEditSession& session,
                              AssetId asset) noexcept {
    World& world = prefabs.GetWorld();
    ErrorCode error = ErrorCode::None;
    for (const ObjectHandle actor : session.Actors()) {
        SaveDestroyActor(world, actor, asset, error);
    }

    for (const PrefabInstanceId id : session.Nested()) {
        SaveDestroyInstance(prefabs, id, asset, error);
    }

    SaveDestroyInstance(prefabs, session.Variant(), asset, error);
    session.Clear();
    if (auto settled = world.Settle(); !settled) {
        Log::Error(LogPrefabApplySave,
                   "Prefab {Prefab} apply could not settle its scratch world after closing the "
                   "editing session: {Error}",
                   asset.value, ErrorCodeName(settled.Error()));
        if (error == ErrorCode::None) {
            error = settled.Error();
        }
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

// set 주소 번호 number(1부터)의 주소다(범위 밖이면 null).
const PrefabNodeAddress* SaveAddressOf(const PrefabOverrideSet& set, usize number) noexcept {
    return number >= 1 && number <= set.addresses.Size() ? &set.addresses[number - 1] : nullptr;
}

} // namespace

bool IsPrefabApplyEditorWorld(const World& world, const PrefabWorld& prefabs) noexcept {
    return world.Kind() == WorldKind::Editor &&
           prefabs.Configuration() == ClassDefaultsConfiguration::Editor;
}

bool IsPrefabEditorOpen(Span<const AssetId> openAssets, Span<PrefabEditSession* const> sessions,
                        AssetId asset) noexcept {
    for (const AssetId open : openAssets) {
        if (open == asset) {
            return true;
        }
    }

    for (const PrefabEditSession* session : sessions) {
        if (session != nullptr && session->Asset() == asset) {
            return true;
        }
    }

    return false;
}

uint64 PrefabSourceRetypedFields(uint32 sourceRetypedFields,
                                 Span<PrefabEditSession* const> sessions) noexcept {
    uint64 count = sourceRetypedFields;
    for (const PrefabEditSession* session : sessions) {
        if (session != nullptr) {
            count += session->RetypedFields();
        }
    }

    return count;
}

Result<void> PrefabRefuseRetypedSource(AssetDiagnostic* failure, AssetId asset) noexcept {
    if (failure != nullptr && failure->error == ErrorCode::None) {
        failure->code = AssetDiagnosticCode::NewerVersion;
        failure->error = ErrorCode::Unsupported;
        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<ObjectHandle> FindPrefabApplyPackage(EditorPackageSet& set, AssetId asset,
                                            AssetDiagnostic* failure) noexcept {
    if (const EditorPackageInfo* info = set.Find(asset)) {
        return Result<ObjectHandle>::Success(info->package);
    }

    return set.Open(asset, nullptr, failure);
}

Result<ContentHash> ReadPrefabContentRevision(EditorPackageSet& set, AssetId asset,
                                              AssetDiagnostic* failure) noexcept {
    auto package = FindPrefabApplyPackage(set, asset, failure);
    if (!package) {
        return Result<ContentHash>::Failure(package.Error());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package.Value(), StringView());
    if (!representative) {
        Log::Error(LogPrefabApplySave,
                   "Prefab {Prefab} could not be applied to: its package has no representative "
                   "object: {Error}",
                   asset.value, ErrorCodeName(representative.Error()));
        return Result<ContentHash>::Failure(representative.Error());
    }

    auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
    if (!borrowed) {
        Log::Error(LogPrefabApplySave,
                   "Prefab {Prefab} could not be applied to: its asset could not be read: {Error}",
                   asset.value, ErrorCodeName(borrowed.Error()));
        return Result<ContentHash>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<ContentHash>::Failure(pointer.Error());
    }

    return Result<ContentHash>::Success(pointer.Value()->contentRevision);
}

Result<void> CopyPrefabPackageInput(EditorPackageSet& set, AssetId asset, PrefabArchetypeInput& out,
                                    AssetDiagnostic* failure) noexcept {
    auto package = FindPrefabApplyPackage(set, asset, failure);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package.Value(), StringView());
    if (!representative) {
        Log::Error(LogPrefabApplySave,
                   "Prefab {Prefab} could not be read: its package has no representative object: "
                   "{Error}",
                   asset.value, ErrorCodeName(representative.Error()));
        return Result<void>::Failure(representative.Error());
    }

    auto owner = registry.Resolve<Package>(access, package.Value());
    if (!owner) {
        Log::Error(LogPrefabApplySave,
                   "Prefab {Prefab} could not be read: its package could not be read: {Error}",
                   asset.value, ErrorCodeName(owner.Error()));
        return Result<void>::Failure(owner.Error());
    }

    auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
    if (!borrowed) {
        Log::Error(LogPrefabApplySave, "Asset {Prefab} could not be read as a prefab: {Error}",
                   asset.value, ErrorCodeName(borrowed.Error()));
        return Result<void>::Failure(borrowed.Error());
    }

    auto ownerPointer = owner.Value().Get();
    if (!ownerPointer) {
        return Result<void>::Failure(ownerPointer.Error());
    }

    auto assetPointer = borrowed.Value().Get();
    if (!assetPointer) {
        return Result<void>::Failure(assetPointer.Error());
    }

    return CopyPrefabArchetypeInput(*ownerPointer.Value(), *assetPointer.Value(), asset,
                                    ContentHash{}, out, failure);
}

bool IsEmptyPrefabAsset(const PrefabAsset& asset) noexcept {
    return asset.base.IsNull() && IsEmptyPrefabOverrideSet(asset.overrides) &&
           asset.objectCount == 0 && asset.body.IsEmpty() && asset.nodeInfo.IsEmpty() &&
           asset.bodyTypes.IsEmpty() && asset.bodySubobjects.IsEmpty() && asset.nested.IsEmpty() &&
           asset.crossReferences.IsEmpty() && asset.aliases.IsEmpty() &&
           asset.pathAliases.IsEmpty();
}

Result<bool> IsEmptyPrefabPackage(EditorPackageSet& set, AssetId asset,
                                  AssetDiagnostic* failure) noexcept {
    auto package = FindPrefabApplyPackage(set, asset, failure);
    if (!package) {
        return Result<bool>::Failure(package.Error());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package.Value(), StringView());
    if (!representative) {
        Log::Error(LogPrefabApplySave,
                   "Prefab {Prefab} could not be read: its package has no representative object: "
                   "{Error}",
                   asset.value, ErrorCodeName(representative.Error()));
        return Result<bool>::Failure(representative.Error());
    }

    auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
    if (!borrowed) {
        Log::Error(LogPrefabApplySave, "Asset {Prefab} could not be read as a prefab: {Error}",
                   asset.value, ErrorCodeName(borrowed.Error()));
        return Result<bool>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<bool>::Failure(pointer.Error());
    }

    return Result<bool>::Success(IsEmptyPrefabAsset(*pointer.Value()));
}

Result<void> SavePrefabApplyLayers(Allocator& allocator, const PrefabApplySaveContext& context,
                                   AssetId asset, AssetId variantBase,
                                   const PrefabApplyLayers& layers,
                                   Array<PrefabOverrideIssue>& issues, PrefabApplySave& save,
                                   AssetDiagnostic* failure) noexcept {
    PrefabWorld& scratchPrefabs = context.scratch->Prefabs();
    World& scratchWorld = scratchPrefabs.GetWorld();
    save.asset = asset;

    // 저장 전 revision(undo 재료).
    auto previous = ReadPrefabContentRevision(*context.set, asset, failure);
    if (!previous) {
        save.error = previous.Error();
        return Result<void>::Success();
    }

    save.previousRevision = previous.Value();

    // 적용 World에 apply 입력으로 연다(실패하면 열기가 spawn한 것을 파괴 요청한다).
    PrefabEditSession session(allocator);
    {
        PrefabEditOpenInput open;
        open.set = context.set;
        open.placements = context.scratch;
        open.asset = asset;
        open.level = context.scratchLevel;
        open.issues = &issues;
        open.apply = &layers;
        open.variantBase = variantBase;
        if (auto opened = OpenPrefabAssetForEditing(open, session, failure); !opened) {
            if (auto settled = scratchWorld.Settle(); !settled) {
                Log::Error(LogPrefabApplySave,
                           "Prefab {Prefab} apply could not settle its scratch world after a "
                           "failed open: {Error}",
                           asset.value, ErrorCodeName(settled.Error()));
            }

            save.error = opened.Error();
            return Result<void>::Success();
        }
    }

    // 저장(안전 지점에서).
    if (auto settled = scratchWorld.Settle(); !settled) {
        Log::Error(LogPrefabApplySave,
                   "Prefab {Prefab} apply could not settle its scratch world before saving: "
                   "{Error}",
                   asset.value, ErrorCodeName(settled.Error()));
        save.error = settled.Error();
    } else {
        auto saved = SavePrefab(allocator, *context.set, *context.lock, scratchWorld,
                                session.SaveInput(scratchPrefabs), asset, failure);
        if (saved) {
            save.saved = true;
            save.written = true;
            save.save = saved.Value();
        } else {
            save.error = saved.Error();
            // 칸 쓰기 뒤 디스크 저장 실패는 메모리 prefab이 새 값이다(SavePrefab 규칙) — 편집기
            // 공급이 그 prefab을 보므로 원 World도 따라가야 한다.
            auto after = ReadPrefabContentRevision(*context.set, asset, nullptr);
            save.written = after && after.Value() != save.previousRevision;
            if (!after) {
                Log::Error(LogPrefabApplySave,
                           "Prefab {Prefab} apply could not read the prefab back after a failed "
                           "save ({Error}); whether the prefab changed in memory is unknown, so "
                           "its instances are not rebased",
                           asset.value, ErrorCodeName(after.Error()));
            }

            if (save.written) {
                Log::Error(LogPrefabApplySave,
                           "Prefab {Prefab} was changed in memory but could not be saved to disk: "
                           "{Error}; rebasing its instances to the changed prefab",
                           asset.value, ErrorCodeName(save.error));
            }
        }
    }

    // 세션 닫기(저장 결과와 상관없이).
    return SaveCloseSession(scratchPrefabs, session, asset);
}

void ClearPrefabApplyMarks(const PrefabOverrideSet& set, Span<const PrefabOverrideEntryRef> closed,
                           PrefabExplicitOverrides& marks) noexcept {
    for (const PrefabOverrideEntryRef& ref : closed) {
        switch (ref.kind) {
        case PrefabOverrideEntryKind::Value: {
            const PrefabValueOverride& value = set.values[ref.entry];
            if (const PrefabNodeAddress* address = SaveAddressOf(set, value.address)) {
                marks.RemoveUnder(*address, value.path.View());
            }

            break;
        }

        case PrefabOverrideEntryKind::Key: {
            // 명시 key는 최상위 key 단위 필드뿐이다(PrefabExplicitKey::field).
            const PrefabKeyOverride& key = set.keys[ref.entry];
            const PrefabNodeAddress* address = SaveAddressOf(set, key.address);
            if (address != nullptr && key.path.Size() == 1) {
                marks.RemoveKey(*address, key.path[0],
                                PathKey{static_cast<ValueKind>(key.keyKind), key.key.View()});
            }

            break;
        }

        case PrefabOverrideEntryKind::Added: {
            const usize number = static_cast<usize>(set.archetypeNodes) + ref.entry + 1;
            if (const PrefabNodeAddress* address = SaveAddressOf(set, number)) {
                marks.Forget(*address);
            }

            break;
        }

        case PrefabOverrideEntryKind::Removed: {
            if (const PrefabNodeAddress* address = SaveAddressOf(set, set.removed[ref.entry])) {
                marks.Forget(*address);
            }

            break;
        }

        case PrefabOverrideEntryKind::CrossReference:
            break;
        }
    }
}

} // namespace rocks::prefab_editor_detail
