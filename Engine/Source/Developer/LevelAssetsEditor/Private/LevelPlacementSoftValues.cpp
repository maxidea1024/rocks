#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>

// 레벨 배치 원소의 스키마 밖 Soft 값 수집이다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md
// 16.36.3절 N3).
namespace rocks {

namespace {

constexpr LogCategory LogLevelPlacementSoft{"LevelAssets"};

// hook이 없는 원소 타입과 그 원소 수다(타입마다 경고 하나).
struct MissingSoftHook {
    TypeId type;
    usize count = 0;
};

Result<void> CountMissingSoftHook(Array<MissingSoftHook>& missing, TypeId type) noexcept {
    for (MissingSoftHook& entry : missing) {
        if (entry.type == type) {
            ++entry.count;
            return Result<void>::Success();
        }
    }

    return missing.TryPushBack(MissingSoftHook{type, 1});
}

} // namespace

Result<AssetTypeHookRegistration>
RegisterLevelPlacementSoftValues(AssetTypeHookTable& table, TypeId elementType,
                                 const LevelPlacementSoftValuesHook& hook) noexcept {
    if (elementType == TypeId{} || hook.collect == nullptr) {
        return Result<AssetTypeHookRegistration>::Failure(ErrorCode::InvalidArgument);
    }

    AssetTypeHooks hooks;
    hooks.extension = &hook;
    hooks.extensionKind = LevelPlacementSoftValuesExtension;
    return table.Register(elementType, hooks);
}

Result<void> CollectLevelPlacementSoftValues(Allocator& allocator, const AssetTypeHookTable* table,
                                             Span<const InstancedStruct<>> placements,
                                             Array<SoftObjectRef<>>& out) noexcept {
    Array<MissingSoftHook> missing(allocator);
    Array<SoftObjectRef<>> local(allocator);
    for (const InstancedStruct<>& element : placements) {
        if (element.IsEmpty()) {
            continue;
        }

        const TypeId type = element.Type().Id();
        const auto* hook = table != nullptr
                               ? static_cast<const LevelPlacementSoftValuesHook*>(
                                     table->FindExtension(type, LevelPlacementSoftValuesExtension))
                               : nullptr;
        if (hook == nullptr) {
            if (auto counted = CountMissingSoftHook(missing, type); !counted) {
                return counted;
            }

            continue;
        }

        local.Clear();
        if (auto collected = hook->collect(allocator, element, local); !collected) {
            Log::Error(LogLevelPlacementSoft,
                       "Level placement soft value hook for type {Type} failed: {Error}", type,
                       ErrorCodeName(collected.Error()));
            return collected;
        }

        if (auto reserved = out.TryReserve(out.Size() + local.Size()); !reserved) {
            return reserved;
        }

        for (SoftObjectRef<>& value : local) {
            SoftObjectRef<> copy(out.GetAllocator());
            if (auto assigned = copy.TryAssign(value); !assigned) {
                return assigned;
            }

            (void)out.TryPushBack(Move(copy));
        }
    }

    // hook이 없으면 그 원소의 payload 안 Soft 값이 의존 표에서 빠질 수 있다(조용히 넘기지 않는다).
    for (const MissingSoftHook& entry : missing) {
        Log::Warning(LogLevelPlacementSoft,
                     "{Count} level placements of type {Type} have no soft value hook; soft "
                     "references inside their payloads are not collected",
                     entry.count, entry.type);
    }

    return Result<void>::Success();
}

} // namespace rocks
