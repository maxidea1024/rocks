#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>

// 레벨 배치 원소의 payload Entity 값 수집이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절
// PA1f3c4, LevelPackage 4.4절).
namespace rocks {

namespace {

constexpr LogCategory LogLevelPlacementEntity{"LevelAssets"};

// hook이 없는 원소 타입과 그 원소 수다(타입마다 경고 하나).
struct MissingEntityHook {
    TypeId type;
    usize count = 0;
};

Result<void> CountMissingEntityHook(Array<MissingEntityHook>& missing, TypeId type) noexcept {
    for (MissingEntityHook& entry : missing) {
        if (entry.type == type) {
            ++entry.count;
            return Result<void>::Success();
        }
    }

    return missing.TryPushBack(MissingEntityHook{type, 1});
}

} // namespace

Result<AssetTypeHookRegistration>
RegisterLevelPlacementEntityValues(AssetTypeHookTable& table, TypeId elementType,
                                   const LevelPlacementEntityValuesHook& hook) noexcept {
    if (elementType == TypeId{} || hook.collect == nullptr) {
        return Result<AssetTypeHookRegistration>::Failure(ErrorCode::InvalidArgument);
    }

    AssetTypeHooks hooks;
    hooks.extension = &hook;
    hooks.extensionKind = LevelPlacementEntityValuesExtension;
    return table.Register(elementType, hooks);
}

Result<void> CollectLevelPlacementEntityValues(Allocator& allocator,
                                               const AssetTypeHookTable* table,
                                               Span<const InstancedStruct<>> placements,
                                               Array<LevelPlacementEntityValue>& out) noexcept {
    Array<MissingEntityHook> missing(allocator);
    Array<LevelPlacementEntityValue> local(allocator);
    for (const InstancedStruct<>& element : placements) {
        if (element.IsEmpty()) {
            continue;
        }

        const TypeId type = element.Type().Id();
        const auto* hook =
            table != nullptr ? static_cast<const LevelPlacementEntityValuesHook*>(
                                   table->FindExtension(type, LevelPlacementEntityValuesExtension))
                             : nullptr;
        if (hook == nullptr) {
            if (auto counted = CountMissingEntityHook(missing, type); !counted) {
                return counted;
            }

            continue;
        }

        local.Clear();
        if (auto collected = hook->collect(allocator, element, local); !collected) {
            Log::Error(LogLevelPlacementEntity,
                       "Level placement entity value hook for type {Type} failed: {Error}", type,
                       ErrorCodeName(collected.Error()));
            return collected;
        }

        if (auto appended = out.TryAppend(local.View()); !appended) {
            return appended;
        }
    }

    // hook이 없으면 그 원소의 payload 안 다른 Level 값이 entityLevels 행을 얻지 못한다(조용히
    // 넘기지 않는다).
    for (const MissingEntityHook& entry : missing) {
        Log::Warning(LogLevelPlacementEntity,
                     "{Count} level placements of type {Type} have no entity value hook; entity "
                     "references inside their payloads get no target level rows",
                     entry.count, entry.type);
    }

    return Result<void>::Success();
}

} // namespace rocks
